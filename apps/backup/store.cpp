#include "backup/store.hpp"

#include "common/process.hpp"
#include "common/text.hpp"

#include <algorithm>
#include <csignal>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <gio/gio.h>
#include <gio/gunixfdlist.h>
#include <iterator>
#include <sys/stat.h>
#include <unistd.h>

namespace nexora::backup {

namespace fs = std::filesystem;

namespace {

volatile std::sig_atomic_t child = 0, stopped = 0;

std::string read_file(const std::string &path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

// Written next to it, then moved: a power cut leaves the old file or the new one.
void write_file(const std::string &path, const std::string &text)
{
    fs::create_directories(fs::path(path).parent_path());
    const std::string next = path + ".new";
    ::unlink(next.c_str());
    const int file = ::open(next.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (file < 0) throw Error("Impossible d'écrire " + path);
    std::size_t done = 0;
    while (done < text.size()) {
        const ssize_t count = ::write(file, text.data() + done, text.size() - done);
        if (count <= 0) break;
        done += static_cast<std::size_t>(count);
    }
    const bool good = done == text.size() && ::fsync(file) == 0;
    ::close(file);
    if (!good || ::rename(next.c_str(), path.c_str()) != 0) {
        ::unlink(next.c_str());
        throw Error("Impossible d'écrire " + path);
    }
}

std::map<std::string, std::string> environment(const std::string &repository, const std::string &password)
{
    std::map<std::string, std::string> result = {{"RESTIC_REPOSITORY", repository}, {"RESTIC_PROGRESS_FPS", "2"}, {"RESTIC_PASSWORD", ""}};
    if (!password.empty()) result["RESTIC_PASSWORD_FILE"] = password;
    return result;
}

std::vector<std::string> restic(const std::string &password, std::vector<std::string> words)
{
    words.insert(words.begin(), "restic");
    if (password.empty()) words.insert(words.begin() + 1, "--insecure-no-password");
    return words;
}

std::string repository(const Settings &settings, const Shelf &shelf) { return shelf.place() + "/" + settings.folder; }
std::string secret(const Settings &settings) { return settings.secret ? password_file() : ""; }

[[noreturn]] void fail(int code, const std::string &messages)
{
    const std::string text = explain(stopped ? 130 : code, messages);
    throw Error(text, code == 12 || text.find("mot de passe") != std::string::npos ? wrong_password : code == 11 ? busy : 1);
}

// A program that was killed, or a PC that went off, leaves its lock behind. restic only
// takes away the locks whose program is gone.
Result patient(const Settings &settings, const Shelf &shelf, const std::vector<std::string> &words)
{
    const auto once = [&](const std::vector<std::string> &command) { return run(restic(secret(settings), command), "", environment(repository(settings, shelf), secret(settings))); };
    Result result = once(words);
    if (result.code == 11 && once({"unlock"}).ok()) result = once(words);
    return result;
}

std::string ask(const Settings &settings, const Shelf &shelf, const std::vector<std::string> &words)
{
    const Result result = patient(settings, shelf, words);
    if (!result.ok()) fail(result.code, result.err);
    return result.out;
}

struct Heard {
    int code = 0;
    std::string messages; // what it complains about
    Json summary;
    long skipped = 0;
};

// Runs restic and reads its lines while it works. Each one is a small JSON object.
Heard listen(const Settings &settings, const Shelf &shelf, const std::vector<std::string> &words, const Watch &watch)
{
    const auto command = restic(secret(settings), words);
    std::vector<const char *> arguments;
    for (const auto &word : command) arguments.push_back(word.c_str());
    arguments.push_back(nullptr);
    GSubprocessLauncher *launcher = g_subprocess_launcher_new(static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_MERGE));
    for (const auto &[name, value] : environment(repository(settings, shelf), secret(settings))) g_subprocess_launcher_setenv(launcher, name.c_str(), value.c_str(), TRUE);
    GError *error = nullptr;
    GSubprocess *process = g_subprocess_launcher_spawnv(launcher, arguments.data(), &error);
    g_object_unref(launcher);
    if (!process) {
        const std::string why = error->message;
        g_error_free(error);
        fail(127, why);
    }
    child = static_cast<std::sig_atomic_t>(std::atoi(g_subprocess_get_identifier(process)));
    if (stopped) ::kill(child, SIGINT);
    GDataInputStream *input = g_data_input_stream_new(g_subprocess_get_stdout_pipe(process));
    Heard heard;
    Step step;
    while (char *text = g_data_input_stream_read_line(input, nullptr, nullptr, nullptr)) {
        try {
            Json line = Json::read(text);
            const std::string kind = line["message_type"].words();
            if (read_step(line, step)) { if (watch) watch(step); }
            else if (kind == "summary") heard.summary = std::move(line);
            else if (kind == "error") {
                heard.skipped++;
                heard.messages += line["error"]["message"].words() + "\n";
            } else if (kind == "exit_error") heard.messages += line["message"].words() + "\n";
        } catch (const Error &) {
            heard.messages += std::string(text) + "\n";
        }
        g_free(text);
    }
    g_subprocess_wait(process, nullptr, nullptr);
    child = 0;
    heard.code = g_subprocess_get_if_exited(process) ? g_subprocess_get_exit_status(process) : 128;
    g_object_unref(input);
    g_object_unref(process);
    return heard;
}

// The PC does not go to sleep in the middle. It works again as soon as "file" closes.
class Awake {
public:
    Awake()
    {
        GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, nullptr);
        if (!bus) return;
        GUnixFDList *files = nullptr;
        GVariant *answer = g_dbus_connection_call_with_unix_fd_list_sync(bus, "org.freedesktop.login1", "/org/freedesktop/login1", "org.freedesktop.login1.Manager", "Inhibit",
            g_variant_new("(ssss)", "sleep:idle", "NEXORA Sauvegarde", "Sauvegarde en cours", "block"), G_VARIANT_TYPE("(h)"), G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &files, nullptr, nullptr);
        if (answer) {
            gint32 index = 0;
            g_variant_get(answer, "(h)", &index);
            if (files) file_ = g_unix_fd_list_get(files, index, nullptr);
            g_variant_unref(answer);
        }
        if (files) g_object_unref(files);
        g_object_unref(bus);
    }
    ~Awake() { if (file_ >= 0) ::close(file_); }
    Awake(const Awake &) = delete;
    Awake &operator=(const Awake &) = delete;

private:
    int file_ = -1;
};

std::string user_units() { return std::string(g_get_user_config_dir()) + "/systemd/user/"; }

}

std::string home() { return g_get_home_dir(); }
std::string settings_file() { return std::string(g_get_user_config_dir()) + "/nexora/backup.conf"; }
// In the folder of the person, and only for them: somebody who can read this file can
// already read the documents that the password protects.
std::string password_file() { return std::string(g_get_user_config_dir()) + "/nexora/backup.key"; }
std::string last_file() { return std::string(g_get_user_state_dir()) + "/nexora/backup"; }

std::vector<Drive> drives()
{
    const Result result = run({"lsblk", "--json", "--bytes", "--output", "PATH,TYPE,FSTYPE,LABEL,UUID,SIZE,FSAVAIL,MOUNTPOINTS,RM,RO,HOTPLUG,TRAN,MODEL,PARTTYPE"});
    if (!result.ok()) throw Error("Impossible de lire la liste des disques : " + trim(result.err));
    return read_drives(Json::read(result.out), home());
}

Settings load()
{
    Settings settings = read_settings(read_file(settings_file()));
    if (settings.keep.empty()) settings.keep.push_back(home());
    return settings;
}

void save(const Settings &settings) { write_file(settings_file(), write_settings(settings)); }
Last load_last() { return read_last(read_file(last_file())); }
void save_last(const Last &last) { write_file(last_file(), write_last(last)); }

Shelf::Shelf(const std::string &uuid, bool ask)
{
    const auto look = [&] {
        for (const auto &drive : drives()) {
            if (drive.uuid != uuid) continue;
            device_ = drive.device;
            place_ = drive.place;
        }
    };
    look();
    if (device_.empty()) throw Error("Le disque de sauvegarde n'est pas branché.", no_drive);
    if (!place_.empty()) return;
    std::vector<std::string> command = {"udisksctl", "mount", "--block-device", device_};
    if (!ask) command.push_back("--no-user-interaction");
    const Result result = run(command);
    look();
    // The desktop may have opened it at the same moment: then it is simply there.
    if (place_.empty()) throw Error("Le disque ne s'ouvre pas : " + trim(result.err), no_drive);
    opened_ = result.ok();
}

bool Shelf::close()
{
    if (!opened_) return false;
    opened_ = false;
    return run({"udisksctl", "unmount", "--block-device", device_, "--no-user-interaction"}).ok();
}

Shelf::~Shelf() { close(); }

std::vector<std::string> existing(const std::string &place)
{
    std::vector<std::string> result;
    std::error_code problem;
    for (const auto &item : fs::directory_iterator(place + "/NEXORA-Sauvegarde", problem))
        if (fs::is_regular_file(item.path() / "config", problem)) result.push_back("NEXORA-Sauvegarde/" + item.path().filename().string());
    std::sort(result.begin(), result.end());
    return result;
}

void prepare(const std::string &uuid, const std::string &password, const std::string &join)
{
    if (password.find_first_of("\r\n") != std::string::npos) throw Error("Le mot de passe doit tenir sur une ligne.", 2);
    const Shelf shelf(uuid, true);
    std::error_code problem;
    if (fs::exists(shelf.place() + "/Windows/System32", problem)) throw Error("C'est le disque de Windows. Choisis-en un autre.");

    Settings settings = load();
    const bool same = settings.uuid == uuid;
    settings.uuid = uuid;
    for (const auto &drive : drives()) if (drive.uuid == uuid) settings.label = drive.label;
    settings.folder = join.empty() ? folder_of(g_get_host_name(), g_get_user_name()) : join;
    settings.secret = !password.empty();
    const std::string folder = shelf.place() + "/" + settings.folder, waiting = password_file() + ".try";
    const auto found = existing(shelf.place());
    const bool here = std::find(found.begin(), found.end(), settings.folder) != found.end();
    if (!join.empty() && !here) throw Error("Cette sauvegarde n'est pas sur le disque.");
    if (settings.secret) write_file(waiting, password);
    const std::string key = settings.secret ? waiting : "";
    // A backup of the same PC is continued: its versions must not be lost. The words
    // below check the password at the same time.
    if (!here) fs::create_directories(folder, problem);
    if (problem) throw Error("Impossible d'écrire sur ce disque : " + problem.message());
    const Result result = run(restic(key, here ? std::vector<std::string> {"cat", "config"} : std::vector<std::string> {"init"}), "", environment(folder, key));
    if (!result.ok()) {
        ::unlink(waiting.c_str());
        // Only what was just made, and only while it is empty.
        if (!here) fs::remove(folder, problem);
        fail(result.code, result.err);
    }
    if (settings.secret) {
        if (::rename(waiting.c_str(), password_file().c_str()) != 0) throw Error("Impossible de garder le mot de passe.");
    } else ::unlink(password_file().c_str());
    if (!same) save_last({});
    automatic(settings, true);
}

Last run_backup(const Settings &settings, const Shelf &shelf, const Watch &watch)
{
    // One at a time, or both would fight for the drive.
    fs::create_directories(fs::path(last_file()).parent_path());
    const int lock = ::open((last_file() + ".lock").c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    struct flock whole {};
    whole.l_type = F_WRLCK;
    if (lock < 0 || ::fcntl(lock, F_OFD_SETLK, &whole) != 0) {
        if (lock >= 0) ::close(lock);
        throw Error("Une sauvegarde est déjà en cours.", busy);
    }
    const Awake awake;
    Last last = load_last();
    try {
        if (!fs::exists(repository(settings, shelf) + "/config")) fail(10, "");
        // What a backup that was cut leaves behind. A lock of a program that still runs stays.
        ask(settings, shelf, {"unlock"});
        std::vector<std::string> words = {"backup", "--json", "--tag", "nexora", "--one-file-system", "--exclude-caches"};
        for (const auto &pattern : left_out(home(), settings.leave)) words.push_back("--exclude=" + pattern);
        words.push_back("--");
        std::error_code problem;
        for (const auto &path : settings.keep) if (fs::exists(path, problem)) words.push_back(path);
        if (words.back() == "--") throw Error("Aucun des dossiers choisis n'existe encore.");
        const Heard heard = listen(settings, shelf, words, watch);
        // 3: some files could not be read. The version exists, without them.
        if (heard.code != 0 && heard.code != 3) fail(heard.code, heard.messages);
        last = {};
        last.when = std::time(nullptr);
        last.files = static_cast<long>(heard.summary["total_files_processed"].whole());
        last.bytes = heard.summary["total_bytes_processed"].whole();
        last.added = heard.summary["data_added"].whole();
        last.skipped = heard.code == 3 ? std::max(heard.skipped, 1L) : 0;
    } catch (const Error &error) {
        last.problem = error.what();
        save_last(last);
        ::close(lock);
        throw;
    }
    save_last(last);
    // Old versions become rarer with time, so the drive does not fill up. When this
    // part fails, the backup is still good.
    run(restic(secret(settings), {"forget", "--tag", "nexora", "--group-by", "host", "--host", g_get_host_name(), "--keep-last", "5", "--keep-daily", "14",
        "--keep-weekly", "8", "--keep-monthly", "24", "--keep-yearly", "10", "--prune"}), "", environment(repository(settings, shelf), secret(settings)));
    ::close(lock);
    return last;
}

std::vector<Version> versions(const Settings &settings, const Shelf &shelf)
{
    std::vector<Version> result;
    for (const auto &item : Json::read(ask(settings, shelf, {"snapshots", "--json"})).list) {
        Version version;
        version.id = item["short_id"].words();
        version.bytes = item["summary"]["total_bytes_processed"].whole();
        for (const auto &path : item["paths"].list) version.folders.push_back(path.words());
        if (GDateTime *time = g_date_time_new_from_iso8601(item["time"].words().c_str(), nullptr)) {
            version.when = g_date_time_to_unix(time);
            g_date_time_unref(time);
        }
        result.push_back(std::move(version));
    }
    std::sort(result.begin(), result.end(), [](const Version &a, const Version &b) { return a.when > b.when; });
    return result;
}

namespace {

// Only what restic itself gives: this goes on its command line.
void check_version(const std::string &version)
{
    if (version.size() < 4 || version.size() > 64 || version.find_first_not_of("0123456789abcdef") != std::string::npos) throw Error("Version inconnue.", 2);
}

void check_path(const std::string &path)
{
    if (path.empty() || path[0] != '/') throw Error("Chemin complet attendu, comme /home/moi/Documents.", 2);
}

}

std::vector<Entry> files(const Settings &settings, const Shelf &shelf, const std::string &version, const std::string &folder)
{
    check_version(version);
    check_path(folder);
    std::vector<Entry> result;
    for (const auto &line : lines(ask(settings, shelf, {"ls", "--json", version, folder}))) {
        const Json item = Json::read(line);
        const fs::path path = item["path"].words();
        // It also gives the folder itself, and the way down to it.
        if (item["name"].words().empty() || path.parent_path() != fs::path(folder)) continue;
        Entry entry;
        entry.name = item["name"].words();
        entry.folder = item["type"].words() == "dir";
        entry.size = item["size"].whole();
        if (GDateTime *time = g_date_time_new_from_iso8601(item["mtime"].words().c_str(), nullptr)) {
            entry.when = g_date_time_to_unix(time);
            g_date_time_unref(time);
        }
        result.push_back(std::move(entry));
    }
    std::sort(result.begin(), result.end(), [](const Entry &a, const Entry &b) {
        return a.folder != b.folder ? a.folder : g_utf8_collate(a.name.c_str(), b.name.c_str()) < 0;
    });
    return result;
}

std::string restore(const Settings &settings, const Shelf &shelf, const std::string &version, const std::string &path, const std::string &wanted, const Watch &watch)
{
    check_version(version);
    check_path(path);
    const fs::path whole = fs::path(path).lexically_normal(), clean = whole.has_filename() ? whole : whole.parent_path();
    const std::string name = clean.filename().string(), parent = clean.parent_path().string();
    bool folder = name.empty();
    if (!folder) {
        const auto around = files(settings, shelf, version, parent);
        const auto found = std::find_if(around.begin(), around.end(), [&](const Entry &entry) { return entry.name == name; });
        if (found == around.end()) throw Error("« " + name + " » n'est pas dans cette version.");
        folder = found->folder;
    }
    std::string base = wanted;
    if (base.empty()) {
        const std::time_t now = std::time(nullptr);
        char moment[32];
        std::strftime(moment, sizeof moment, "%Y-%m-%d à %Hh%M", std::localtime(&now));
        base = home() + "/Restauré le " + moment;
    }
    // Never over something that exists, even from a restoration a minute ago.
    std::error_code problem;
    std::string target = base;
    for (int count = 2; fs::exists(fs::symlink_status(target + "/" + name, problem)) && count < 1000; count++) target = base + " (" + std::to_string(count) + ")";
    fs::create_directories(target, problem);
    if (problem) throw Error("Impossible de créer " + target + " : " + problem.message());

    std::vector<std::string> words = {"restore", "--json"};
    if (folder) {
        words.insert(words.end(), {"--target", target + (name.empty() ? "" : "/" + name), version + ":" + clean.string()});
    } else words.insert(words.end(), {"--target", target, "--include", "/" + literal(name), version + ":" + parent});
    const Heard heard = listen(settings, shelf, words, watch);
    if (heard.code != 0) fail(heard.code, heard.messages);
    return target;
}

void verify(const Settings &settings, const Shelf &shelf)
{
    // Reads the list of everything, and up to 5 GB of the content, chosen at random:
    // reading a whole big drive would take hours.
    const Result result = patient(settings, shelf, {"check", "--read-data-subset=5G"});
    if (result.ok()) return;
    if (result.code == 10 || result.code == 11 || result.code == 12 || stopped) fail(result.code, result.err);
    throw Error("La sauvegarde est abîmée. Le disque fatigue peut-être : recommence une sauvegarde sur un autre disque.\n" + trim(result.err).substr(0, 600));
}

void automatic(Settings &settings, bool on)
{
    std::error_code problem;
    const std::string unit = "nexora-backup.service", source = "/usr/lib/systemd/user/";
    // The link of an older drive must go too.
    for (const auto &item : fs::directory_iterator(user_units(), problem))
        if (item.path().filename().string().rfind("dev-disk-by", 0) == 0 && fs::is_symlink(fs::symlink_status(item.path() / unit, problem))) {
            fs::remove(item.path() / unit, problem);
            fs::remove(item.path(), problem);
        }
    fs::remove(user_units() + "timers.target.wants/nexora-backup.timer", problem);
    if (on) {
        const auto link = [&](const std::string &folder, const std::string &name) {
            fs::create_directories(user_units() + folder);
            fs::create_symlink(source + name, user_units() + folder + "/" + name);
        };
        link(unit_of(settings.uuid) + ".wants", unit);
        // For a drive that stays plugged in.
        link("timers.target.wants", "nexora-backup.timer");
    }
    settings.automatic = on;
    save(settings);
    run({"systemctl", "--user", "daemon-reload"});
    run({"systemctl", "--user", on ? "start" : "stop", "nexora-backup.timer"});
}

void stop()
{
    stopped = 1;
    if (child > 0) ::kill(child, SIGINT);
}

}
