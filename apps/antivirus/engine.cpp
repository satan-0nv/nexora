#include "antivirus/engine.hpp"

#include "common/process.hpp"
#include "common/text.hpp"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <gio/gio.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nexora::antivirus {

namespace fs = std::filesystem;

namespace {

// ClamAV says "OK" for a file that is over its limit, without reading it. Same
// limit here, so that such a file is counted as skipped.
constexpr off_t too_big = 500L * 1024 * 1024;

fs::path data() { return fs::path(g_get_user_data_dir()) / "nexora"; }
fs::path config() { return fs::path(g_get_user_config_dir()) / "nexora"; }

void private_folder(const fs::path &path)
{
    std::error_code problem;
    fs::create_directories(path, problem);
    if (problem || chmod(path.c_str(), 0700) != 0) throw Error("Impossible d'écrire dans " + path.string());
}

class File {
public:
    explicit File(int number) : number_(number) {}
    ~File() { if (number_ >= 0) close(number_); }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    int get() const { return number_; }

private:
    int number_;
};

std::string hash_of(int file)
{
    GChecksum *sum = g_checksum_new(G_CHECKSUM_SHA256);
    unsigned char part[65536];
    ssize_t size = 0;
    if (lseek(file, 0, SEEK_SET) == 0)
        while ((size = ::read(file, part, sizeof(part))) > 0) g_checksum_update(sum, part, size);
    else size = -1;
    const std::string result = size < 0 ? "" : g_checksum_get_string(sum);
    g_checksum_free(sum);
    return result;
}

// Opens the file itself, never what a link points to: a link could be changed
// between the scan and now to make us move something else.
int open_plain(const std::string &path, struct stat &about)
{
    const int file = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (file < 0) return -1;
    if (fstat(file, &about) == 0 && S_ISREG(about.st_mode)) return file;
    close(file);
    return -1;
}

// For another disk, where a file cannot simply change its name.
bool copy_to(int from, const fs::path &to, mode_t mode)
{
    const File target(open(to.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (target.get() < 0 || lseek(from, 0, SEEK_SET) != 0) return false;
    char part[65536];
    ssize_t size = 0;
    bool good = true;
    while (good && (size = ::read(from, part, sizeof(part))) > 0)
        for (ssize_t done = 0, step = 0; good && done < size; done += step) {
            step = ::write(target.get(), part + done, static_cast<std::size_t>(size - done));
            good = step > 0;
        }
    good = good && size == 0 && fchmod(target.get(), mode) == 0 && fsync(target.get()) == 0;
    if (!good) unlink(to.c_str());
    return good;
}

bool valid_id(const std::string &id)
{
    return !id.empty() && id.size() < 64 && std::all_of(id.begin(), id.end(), [](char c) { return g_ascii_isalnum(c) || c == '-'; });
}

Kept read_info(const std::string &id)
{
    Kept result;
    if (!valid_id(id)) throw Error("Ce fichier n'est pas dans la quarantaine.");
    GKeyFile *file = g_key_file_new();
    const std::string path = quarantine_folder() + "/" + id + ".info";
    if (g_key_file_load_from_file(file, path.c_str(), G_KEY_FILE_NONE, nullptr)) {
        const auto text = [&](const char *key) {
            char *value = g_key_file_get_string(file, "file", key, nullptr);
            const std::string copy = value ? value : "";
            g_free(value);
            return copy;
        };
        result = {id, from_uri(text("uri")), text("name"), text("sha256"), g_key_file_get_int64(file, "file", "when", nullptr),
                  static_cast<unsigned>(g_key_file_get_integer(file, "file", "mode", nullptr))};
    }
    g_key_file_free(file);
    if (result.path.empty()) throw Error("Ce fichier n'est pas dans la quarantaine.");
    return result;
}

// clamscan reads its list line by line, with room for 1024 characters.
bool plain_line(const std::string &path)
{
    return path.size() < 1000 && path.find('\n') == std::string::npos && path.back() != '\r';
}

long free_memory()
{
    std::ifstream file("/proc/meminfo");
    long value = 0;
    for (std::string line; std::getline(file, line);)
        if (line.rfind("MemAvailable:", 0) == 0) number(words(line).at(1), 0, 1L << 40, value);
    return value;
}

// The list of files, for clamscan. It lives in memory and has no name: nobody
// else reads it, and nothing is left behind.
int list_of(const std::vector<std::string> &files)
{
    const int file = memfd_create("nexora-scan", MFD_CLOEXEC);
    if (file < 0) throw Error("Pas assez de mémoire pour préparer l'analyse.");
    std::string text;
    for (const auto &name : files) text += name + "\n";
    for (std::size_t done = 0; done < text.size();) {
        const ssize_t step = ::write(file, text.data() + done, text.size() - done);
        if (step <= 0) {
            close(file);
            throw Error("Pas assez de mémoire pour préparer l'analyse.");
        }
        done += static_cast<std::size_t>(step);
    }
    return file;
}

}

std::string to_uri(const std::string &path)
{
    char *text = g_filename_to_uri(path.c_str(), nullptr, nullptr);
    const std::string result = text ? text : "";
    g_free(text);
    return result;
}

std::string from_uri(const std::string &text)
{
    if (text.rfind("file://", 0) != 0) return text;
    char *path = g_filename_from_uri(text.c_str(), nullptr, nullptr);
    const std::string result = path ? path : "";
    g_free(path);
    return result;
}

// --- ClamAV

Signatures signatures()
{
    Signatures result;
    result.program = access("/usr/bin/clamscan", X_OK) == 0;
    fs::file_time_type newest {};
    std::error_code problem;
    for (const auto &item : fs::directory_iterator("/var/lib/clamav", problem)) {
        const std::string kind = item.path().extension().string();
        if (kind != ".cvd" && kind != ".cld" && kind != ".ndb") continue;
        const auto time = item.last_write_time(problem);
        newest = result.present ? std::max(newest, time) : time;
        result.present = true;
    }
    if (result.present) result.days = std::chrono::duration_cast<std::chrono::hours>(fs::file_time_type::clock::now() - newest).count() / 24;
    result.daily = fs::is_symlink("/etc/systemd/system/timers.target.wants/clamav-freshclam-once.timer", problem);
    return result;
}

std::string downloads()
{
    const std::string home = g_get_home_dir();
    if (const char *folder = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD); folder && home != folder) return folder;
    for (const char *name : {"/Téléchargements", "/Downloads"})
        if (fs::is_directory(home + name)) return home + name;
    return home + "/Downloads";
}

// Where a virus arrives, and where it hides to start again with the PC.
std::vector<std::string> quick_places()
{
    const std::string home = g_get_home_dir();
    std::vector<std::string> result = {downloads()};
    if (const char *desk = g_get_user_special_dir(G_USER_DIRECTORY_DESKTOP); desk && home != desk) result.push_back(desk);
    for (const char *name : {"/.config/autostart", "/.config/systemd/user", "/.local/bin", "/bin", "/.local/share/applications", "/.bashrc", "/.bash_profile", "/.profile", "/.xprofile"})
        result.push_back(home + name);
    for (const char *name : {"/tmp", "/var/tmp", "/dev/shm"}) result.push_back(name);
    // The programs that run now, unless they belong to a package of the system.
    std::error_code problem;
    for (const auto &item : fs::directory_iterator("/proc", problem)) {
        std::error_code hidden;
        const fs::path program = fs::read_symlink(item.path() / "exe", hidden);
        if (!hidden && program.string().rfind("/usr/", 0) != 0 && fs::is_regular_file(program, hidden)) result.push_back(program.string());
    }
    std::sort(result.begin(), result.end());
    result.erase(std::unique(result.begin(), result.end()), result.end());
    result.erase(std::remove_if(result.begin(), result.end(), [](const std::string &path) { return !fs::exists(path); }), result.end());
    return result;
}

std::vector<std::string> everything() { return {"/"}; }

std::vector<std::string> files_below(const std::vector<std::string> &targets, unsigned long &skipped)
{
    // Not files on a disk, the signatures themselves, and what is already kept.
    const std::set<std::string> closed = {"/proc", "/sys", "/dev", "/run", "/var/lib/clamav", "/var/cache/pacman/pkg", "/timeshift", quarantine_folder()};
    std::vector<std::string> result;
    std::set<std::string> known;
    const auto add = [&](const std::string &path) {
        struct stat about {};
        if (lstat(path.c_str(), &about) != 0 || !S_ISREG(about.st_mode) || about.st_size == 0) return;
        if (access(path.c_str(), R_OK) != 0 || about.st_size > too_big || !plain_line(path)) skipped++;
        else if (known.insert(path).second) result.push_back(path);
    };
    for (const auto &target : targets) {
        std::error_code problem;
        // What the person chooses may be a link; the links below it are not followed.
        const fs::path start = fs::canonical(target, problem);
        if (problem) { skipped++; continue; }
        if (!fs::is_directory(start, problem)) { add(start.string()); continue; }
        if (access(start.c_str(), R_OK | X_OK) != 0) { skipped++; continue; }
        fs::recursive_directory_iterator item(start, fs::directory_options::none, problem), end;
        while (!problem && item != end) {
            const std::string path = item->path().string();
            std::error_code hidden;
            const auto kind = item->symlink_status(hidden).type();
            if (kind == fs::file_type::directory) {
                if (closed.count(path)) item.disable_recursion_pending();
                else if (access(path.c_str(), R_OK | X_OK) != 0) {
                    item.disable_recursion_pending();
                    // Every service has one of these in /tmp, and nobody else may look.
                    if (item->path().filename().string().rfind("systemd-private-", 0) != 0) skipped++;
                }
            } else if (kind == fs::file_type::regular) add(path);
            item.increment(problem);
        }
        if (problem) skipped++;
    }
    return result;
}

bool read_verdict(const std::string &line, Find &found)
{
    const std::string end = " FOUND";
    if (line.size() <= end.size() || line.compare(line.size() - end.size(), end.size(), end) != 0) return false;
    // The name of a virus has no ": " in it, but the name of a file may.
    const auto at = line.rfind(": ");
    if (at == std::string::npos || at == 0) return false;
    found = {line.substr(0, at), line.substr(at + 2, line.size() - end.size() - at - 2)};
    return true;
}

Report scan(const std::vector<std::string> &targets, const Progress &progress)
{
    const Signatures known = signatures();
    if (!known.program) throw Error("L'antivirus n'est pas installé : sudo nexora-antivirus install", missing);
    if (!known.present) throw Error("Les signatures de virus manquent : sudo nexora-antivirus update", missing);
    Report report;
    const auto files = files_below(targets, report.skipped);
    if (files.empty() && report.skipped) throw Error("Ces fichiers n'ont pas pu être lus, donc pas analysés.");
    if (files.empty()) return report;
    // The signatures take more than 1 GB once loaded. Better to say no than to
    // freeze a small PC.
    if (free_memory() < 1300000) throw Error("Pas assez de mémoire libre : l'analyse demande environ 1,3 Go. Ferme des programmes, puis réessaie.", no_memory);

    const std::string limit = std::to_string(too_big / 1024 / 1024) + "M";
    const char *const command[] = {"nice", "-n", "10", "clamscan", "--no-summary", "--stdout", "--max-filesize", limit.c_str(), "--max-scansize", "1000M", "--file-list=/proc/self/fd/3", nullptr};
    GSubprocessLauncher *launcher = g_subprocess_launcher_new(static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE));
    g_subprocess_launcher_setenv(launcher, "LC_ALL", "C.UTF-8", TRUE);
    g_subprocess_launcher_take_fd(launcher, list_of(files), 3);
    // Closing the window stops the scan, also here.
    g_subprocess_launcher_set_child_setup(launcher, +[](gpointer) { prctl(PR_SET_PDEATHSIG, SIGTERM); }, nullptr, nullptr);
    GError *error = nullptr;
    GSubprocess *process = g_subprocess_launcher_spawnv(launcher, command, &error);
    g_object_unref(launcher);
    if (!process) {
        const std::string why = error->message;
        g_error_free(error);
        throw Error("L'analyse n'a pas pu commencer : " + why);
    }
    GDataInputStream *input = g_data_input_stream_new(g_subprocess_get_stdout_pipe(process));
    const auto fine = ignored();
    unsigned long done = 0;
    if (progress) progress(0, files.size());
    while (char *text = g_data_input_stream_read_line(input, nullptr, nullptr, nullptr)) {
        const std::string line = text;
        g_free(text);
        Find found;
        // One line for each file: "name: OK", "name: Virus FOUND" or a problem.
        if (line.find(": ") == std::string::npos) continue;
        done++;
        if (read_verdict(line, found)) {
            if (!fine.count(fingerprint(found.path))) report.found.push_back(found);
        } else if (line.size() < 4 || line.compare(line.size() - 4, 4, ": OK") != 0) report.skipped++;
        else report.files++;
        if (progress) progress(done, files.size());
    }
    g_object_unref(input);
    g_subprocess_wait(process, nullptr, nullptr);
    const int code = g_subprocess_get_if_exited(process) ? g_subprocess_get_exit_status(process) : 128;
    g_object_unref(process);
    // 0: nothing, 1: something found, 2: some files could not be read.
    if (code > 2 || done == 0) throw Error("L'analyse n'a pas pu aller au bout. Le résultat n'est pas fiable.");
    report.files += report.found.size();
    // A file that vanished, or one that ClamAV had nothing to say about.
    if (done < files.size()) report.skipped += files.size() - done;
    return report;
}

// --- Quarantine

std::string quarantine_folder() { return (data() / "quarantine").string(); }

std::string fingerprint(const std::string &path)
{
    struct stat about {};
    const File file(open_plain(path, about));
    return file.get() < 0 ? "" : hash_of(file.get());
}

std::vector<Kept> kept()
{
    std::vector<Kept> result;
    std::error_code problem;
    for (const auto &item : fs::directory_iterator(quarantine_folder(), problem)) {
        if (item.path().extension() != ".info") continue;
        try { result.push_back(read_info(item.path().stem().string())); } catch (const Error &) { }
    }
    std::sort(result.begin(), result.end(), [](const Kept &a, const Kept &b) { return a.when != b.when ? a.when > b.when : a.id > b.id; });
    return result;
}

Kept keep(const std::string &path, const std::string &name)
{
    struct stat about {};
    const File file(open_plain(path, about));
    if (file.get() < 0) throw Error("Ce fichier n'existe plus, ou n'est pas un fichier ordinaire : " + path);
    if (about.st_uid != geteuid())
        throw Error("Ce fichier appartient au système ou à un autre compte : NEXORA n'y touche pas. S'il vient d'un paquet, réinstalle ce paquet : " + path);
    private_folder(quarantine_folder());

    Kept result {"", path, name, hash_of(file.get()), static_cast<long long>(std::time(nullptr)), about.st_mode & 0777};
    char *random = g_uuid_string_random();
    result.id = std::to_string(result.when) + "-" + std::string(random).substr(0, 8);
    g_free(random);
    const std::string base = quarantine_folder() + "/" + result.id;

    // The note first: a kept file always says where it came from.
    GKeyFile *note = g_key_file_new();
    g_key_file_set_string(note, "file", "uri", to_uri(path).c_str());
    g_key_file_set_string(note, "file", "name", name.c_str());
    g_key_file_set_string(note, "file", "sha256", result.hash.c_str());
    g_key_file_set_int64(note, "file", "when", result.when);
    g_key_file_set_integer(note, "file", "mode", static_cast<int>(result.mode));
    const bool noted = g_key_file_save_to_file(note, (base + ".info").c_str(), nullptr);
    g_key_file_free(note);
    if (!noted) throw Error("La quarantaine n'a pas pu être écrite. Le disque est peut-être plein.");

    // Nobody can run it, or open it by accident with a double click.
    bool moved = rename(path.c_str(), (base + ".kept").c_str()) == 0;
    if (moved) chmod((base + ".kept").c_str(), 0400);
    else if (errno == EXDEV && copy_to(file.get(), base + ".kept", 0400)) {
        moved = unlink(path.c_str()) == 0;
        if (!moved) unlink((base + ".kept").c_str());
    }
    if (!moved) {
        unlink((base + ".info").c_str());
        throw Error("Ce fichier n'a pas pu être déplacé : " + path);
    }
    return result;
}

Kept restore(const std::string &id)
{
    const Kept item = read_info(id);
    const std::string base = quarantine_folder() + "/" + id;
    struct stat about {};
    if (lstat(item.path.c_str(), &about) == 0) throw Error("Un autre fichier a pris sa place : " + item.path + ". Déplace-le d'abord.");
    std::error_code problem;
    fs::create_directories(fs::path(item.path).parent_path(), problem);
    // Written down before the file is back: the guard must not catch it again.
    private_folder(config());
    std::ofstream(config() / "antivirus-ignored", std::ios::app) << item.hash << '\n';
    // "link" refuses to replace a file that would have appeared in between.
    bool moved = link((base + ".kept").c_str(), item.path.c_str()) == 0;
    if (!moved && errno != EEXIST) {
        const File file(open((base + ".kept").c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC));
        moved = file.get() >= 0 && copy_to(file.get(), item.path, 0600);
    }
    if (!moved) throw Error("Ce fichier n'a pas pu être remis à sa place : " + item.path);
    chmod(item.path.c_str(), item.mode & 0777);
    unlink((base + ".kept").c_str());
    unlink((base + ".info").c_str());
    return item;
}

Kept erase(const std::string &id)
{
    const Kept item = read_info(id);
    const std::string base = quarantine_folder() + "/" + id;
    if (unlink((base + ".kept").c_str()) != 0 && errno != ENOENT) throw Error("Ce fichier n'a pas pu être supprimé.");
    unlink((base + ".info").c_str());
    return item;
}

std::set<std::string> ignored()
{
    std::set<std::string> result;
    std::ifstream file(config() / "antivirus-ignored");
    for (std::string line; std::getline(file, line);)
        if (line.size() == 64) result.insert(line);
    return result;
}

// By content and not by name: a virus that takes the name of an ignored file is
// still found.
void ignore(const std::string &path)
{
    const std::string hash = fingerprint(path);
    if (hash.empty()) throw Error("Ce fichier ne peut pas être lu : " + path);
    if (ignored().count(hash)) return;
    private_folder(config());
    std::ofstream file(config() / "antivirus-ignored", std::ios::app);
    if (!(file << hash << '\n')) throw Error("Le réglage n'a pas pu être écrit.");
}

// --- History

void remember(const std::string &kind, const Report &report)
{
    private_folder(data());
    const fs::path path = data() / "antivirus-history";
    std::vector<std::string> before;
    {
        std::ifstream file(path);
        for (std::string line; std::getline(file, line);) before.push_back(line);
    }
    if (before.size() > 99) before.erase(before.begin(), before.end() - 99);
    std::ofstream file(path, std::ios::trunc);
    for (const auto &line : before) file << line << '\n';
    file << std::time(nullptr) << '\t' << kind << '\t' << report.files << '\t' << report.found.size() << '\t' << report.skipped << '\n';
}

std::vector<Visit> history()
{
    std::vector<Visit> result;
    std::ifstream file(data() / "antivirus-history");
    for (std::string line; std::getline(file, line);) {
        const auto parts = split(line, '\t');
        long when = 0, files = 0, found = 0, skipped = 0;
        if (parts.size() != 5 || !number(parts[0], 0, 1L << 40, when) || !number(parts[2], 0, 1L << 40, files)
            || !number(parts[3], 0, 1L << 40, found) || !number(parts[4], 0, 1L << 40, skipped)) continue;
        result.push_back({when, parts[1], static_cast<unsigned long>(files), static_cast<unsigned long>(found), static_cast<unsigned long>(skipped)});
    }
    std::reverse(result.begin(), result.end());
    return result;
}

}
