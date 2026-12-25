#include "snapshots/store.hpp"

#include "common/json.hpp"
#include "common/process.hpp"
#include "common/text.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <sched.h>
#include <set>
#include <sstream>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace nexora::snapshots {

namespace {

constexpr const char *work = "/run/nexora-snapshots";      // only root, and only this program sees what is mounted there
constexpr const char *copies = "/boot/nexora";
constexpr const char *mark = "/boot/nexora/tidy";          // asks for tidy() at the next start
constexpr const char *ready = "/boot/nexora/next";         // the kernels of a state, before they replace the others
constexpr const char *went_back = "/run/nexora-snapshots.done"; // the PC has to start again
constexpr const char *menu_file = "/boot/grub/nexora-snapshots.cfg";
constexpr const char *public_list = "/var/log/nexora-snapshots";
constexpr const char *folder = "@snapshots";
constexpr const char *next = "@nexora-next", *before = "@nexora-before";
constexpr std::size_t keep_usual = 5, keep_crowded = 2;
constexpr unsigned long long boot_reserve = 300ULL << 20; // for the next kernel

std::string read_file(const std::string &path)
{
    std::ifstream file(path, std::ios::binary);
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

// All of it or nothing, even when the power goes away: these files start the PC.
void write_file(const std::string &path, const std::string &text, mode_t mode = 0600)
{
    const std::string part = path + ".part";
    const int file = open(part.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, mode);
    if (file < 0) throw Error("Impossible d'écrire " + path + " : " + std::strerror(errno));
    std::size_t done = 0;
    while (done < text.size()) {
        const ssize_t count = write(file, text.data() + done, text.size() - done);
        if (count <= 0) break;
        done += static_cast<std::size_t>(count);
    }
    const bool good = done == text.size() && fsync(file) == 0;
    close(file);
    if (!good || std::rename(part.c_str(), path.c_str()) != 0) {
        unlink(part.c_str());
        throw Error("Impossible d'écrire " + path + " : le disque est peut-être plein");
    }
}

std::string must(const std::vector<std::string> &command, const std::string &failure)
{
    const Result result = run(command);
    if (result.ok()) return result.out;
    const auto said = lines(result.err.empty() ? result.out : result.err);
    throw Error(failure + (said.empty() ? "" : " (" + trim(said.back()) + ")"));
}

void keep_file(const std::string &from, const std::string &to)
{
    std::error_code error;
    const std::string part = to + ".part";
    if (!fs::copy_file(from, part, fs::copy_options::overwrite_existing, error)) throw Error("Copie de " + from + " impossible : " + error.message());
    const int file = open(part.c_str(), O_RDONLY | O_CLOEXEC);
    const bool good = file >= 0 && fsync(file) == 0;
    if (file >= 0) close(file);
    if (!good || std::rename(part.c_str(), to.c_str()) != 0) {
        unlink(part.c_str());
        throw Error("Copie de " + from + " impossible");
    }
}

bool space(const std::string &path, unsigned long long &free, unsigned long long &size)
{
    struct statvfs now {};
    if (statvfs(path.c_str(), &now) != 0) return false;
    free = static_cast<unsigned long long>(now.f_bavail) * now.f_frsize;
    size = static_cast<unsigned long long>(now.f_blocks) * now.f_frsize;
    return true;
}

bool is_hash(const std::string &name)
{
    return name.size() == 16 && name.find_first_not_of("0123456789abcdef") == std::string::npos;
}

// pacman was at work when it asked for this state: its lock is in the copy.
void unlock_pacman(const std::string &root) { unlink((root + "/var/lib/pacman/db.lck").c_str()); }

void show_in(const std::string &from, const std::string &to)
{
    if (::mount(from.c_str(), to.c_str(), nullptr, MS_BIND | MS_REC, nullptr) != 0) throw Error("Impossible d'ouvrir " + from + " : " + std::strerror(errno));
}

} // namespace

Place where()
{
    Place place;
    const Json answer = Json::read(run({"findmnt", "--json", "--nofsroot", "--output", "SOURCE,FSTYPE,FSROOT", "/"}).out);
    if (answer["filesystems"].list.empty()) return place;
    const Json &root = answer["filesystems"].list.front();
    place.running = volume_name(root["fsroot"].words());
    if (root["fstype"].words() != "btrfs" || place.running.empty()) return place;
    place.device = root["source"].words();
    place.mode = place.running == before ? Mode::replaced : Mode::normal;
    // "@snapshots/ID/trial"
    if (place.running.rfind(std::string(folder) + "/", 0) == 0) {
        place.state = place.running.substr(std::strlen(folder) + 1, 15);
        place.mode = valid(place.state) ? Mode::trial : Mode::none;
    }
    if (place.mode != Mode::none && access(went_back, F_OK) == 0) place.mode = Mode::replaced;
    place.boot = run({"mountpoint", "-q", "/boot"}).ok() && access("/boot/grub", F_OK) == 0;
    return place;
}

std::vector<State> shown()
{
    std::vector<State> result;
    std::string part;
    for (const auto &line : lines(read_file(public_list))) {
        if (line.rfind("id=", 0) == 0 && !part.empty()) { result.push_back(read_about(part)); part.clear(); }
        part += line + "\n";
    }
    if (!part.empty()) result.push_back(read_about(part));
    result.erase(std::remove_if(result.begin(), result.end(), [](const State &state) { return state.id.empty(); }), result.end());
    return result;
}

Store::Store(Say say) : place_(where()), say_(std::move(say))
{
    if (geteuid() != 0) throw Error("Les droits administrateur sont nécessaires.", 2);
    if (place_.mode == Mode::none) throw Error("Ce PC n'a pas été installé pour revenir en arrière au démarrage.", 3);
    lock_ = open("/run/nexora-snapshots.lock", O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (lock_ < 0 || flock(lock_, LOCK_EX | LOCK_NB) != 0) throw Error("Un point de retour est déjà en cours de création.", 7);
    // What is mounted from here on is only seen by this program, and leaves with it.
    if (unshare(CLONE_NEWNS) != 0 || ::mount(nullptr, "/", nullptr, MS_REC | MS_PRIVATE, nullptr) != 0) throw Error(std::string("Isolation impossible : ") + std::strerror(errno));
    fs::create_directories(std::string(work) + "/top");
    chmod(work, 0700);
    if (::mount(place_.device.c_str(), (std::string(work) + "/top").c_str(), "btrfs", MS_NOATIME, "subvolid=5") != 0)
        throw Error("Impossible d'ouvrir le disque du système : " + std::string(std::strerror(errno)));
    if (access(top(folder).c_str(), F_OK) != 0) must({"btrfs", "subvolume", "create", top(folder)}, "Impossible de préparer le dossier des points de retour");
    chmod(top(folder).c_str(), 0700);
}

Store::~Store()
{
    if (lock_ >= 0) close(lock_);
}

std::string Store::top(const std::string &path) const { return std::string(work) + "/top/" + path; }

// The volume that starts every day. A trial runs on another one, and has to ask.
std::string Store::main_volume() const
{
    if (place_.mode == Mode::normal) return place_.running;
    const std::string name = trim(read_file(top(std::string(folder) + "/main")));
    return name.empty() || name.find("..") != std::string::npos ? "@" : name;
}

std::vector<State> Store::states() const
{
    std::vector<State> result;
    for (const auto &item : fs::directory_iterator(top(folder))) {
        const std::string id = item.path().filename();
        if (!valid(id)) continue;
        State state = read_about(read_file(item.path() / "about"));
        if (state.id == id) result.push_back(std::move(state));
    }
    std::sort(result.begin(), result.end(), [](const State &a, const State &b) { return a.id > b.id; });
    return result;
}

// Until the work is over: after a power cut, the next start cleans up.
void Store::ask_tidy() const
{
    fs::create_directories(copies);
    write_file(mark, "");
}

void Store::save(const State &state) const { write_file(top(std::string(folder) + "/" + state.id + "/about"), write_about(state)); }

// The kernel and its images, as they are now in the boot partition. The same file is
// only kept once: most states share their kernel with the one before.
void Store::copy_boot_files(State &state)
{
    if (!place_.boot) return;
    const Entry daily = daily_entry(read_file("/boot/grub/grub.cfg"));
    if (!daily.found()) return;
    std::vector<std::string> names = {daily.kernel}, wanted;
    names.insert(names.end(), daily.images.begin(), daily.images.end());
    unsigned long long needed = 0, free = 0, size = 0;
    for (const auto &name : names) {
        const std::string source = "/boot/" + volume_name(name);
        const std::string hash = must({"sha256sum", "--", source}, "Impossible de lire " + source).substr(0, 16);
        if (!is_hash(hash)) throw Error("Somme de contrôle inattendue pour " + source);
        wanted.push_back(hash + "/" + fs::path(source).filename().string());
        std::error_code none;
        if (!fs::exists(std::string(copies) + "/" + wanted.back(), none)) needed += fs::file_size(source);
    }
    // The boot partition is small, and a new kernel must still fit in it.
    while (space("/boot", free, size) && free < needed + boot_reserve) {
        const auto old = outdated(states(), 1);
        if (old.empty()) return; // kept without an entry in the menu: the window can still go back to it
        remove(old.front());
    }
    for (std::size_t i = 0; i < names.size(); i++) {
        const std::string target = std::string(copies) + "/" + wanted[i];
        fs::create_directories(fs::path(target).parent_path());
        if (!fs::exists(target)) keep_file("/boot/" + volume_name(names[i]), target);
    }
    std::vector<std::string> paths;
    for (const auto &file : wanted) paths.push_back("/nexora/" + file);
    state.files = wanted;
    state.entry = entry_for(daily, std::string(folder) + "/" + state.id + "/trial", state.id, paths);
}

State Store::make(const std::string &volume, const std::string &why, bool automatic)
{
    State state;
    state.when = std::time(nullptr);
    state.id = id_of(state.when);
    while (fs::exists(top(std::string(folder) + "/" + state.id))) state.id = id_of(++state.when);
    state.why = why;
    state.automatic = automatic;
    const std::string part = top(std::string(folder) + "/.new-" + state.id), place = top(std::string(folder) + "/" + state.id);
    fs::create_directory(part);
    try {
        must({"btrfs", "subvolume", "snapshot", "-r", top(volume), part + "/system"}, "Le point de retour n'a pas pu être créé");
        must({"btrfs", "subvolume", "snapshot", part + "/system", part + "/trial"}, "Le point de retour n'a pas pu être créé");
        unlock_pacman(part + "/trial");
        copy_boot_files(state);
        std::error_code none;
        for (const auto &item : fs::directory_iterator(part + "/system/usr/lib/modules", none)) {
            if (trim(read_file(item.path() / "pkgbase")) == "linux") state.kernel = item.path().filename();
        }
        write_file(part + "/about", write_about(state));
        fs::rename(part, place);
    } catch (...) {
        for (const char *name : {"/trial", "/system"}) run({"btrfs", "subvolume", "delete", part + name});
        std::error_code none;
        fs::remove_all(part, none);
        throw;
    }
    if (place_.mode == Mode::normal) write_file(top(std::string(folder) + "/main"), place_.running + "\n");
    return state;
}

State Store::create(const std::string &why, bool automatic)
{
    if (place_.mode == Mode::replaced) throw Error("Redémarre d'abord : le PC vient de revenir à un autre état.", 6);
    ask_tidy();
    const State state = make(place_.running, why, automatic);
    prune();
    write_menu();
    if (place_.mode == Mode::normal) unlink(mark);
    return state;
}

void Store::remove(const std::string &id)
{
    if (!valid(id)) throw Error("Ce point de retour n'existe pas.", 2);
    if (id == place_.state) throw Error("Le PC fonctionne sur cet état en ce moment.", 6);
    const std::string place = top(std::string(folder) + "/" + id), old = top(std::string(folder) + "/.old-" + id);
    if (!fs::exists(place)) throw Error("Ce point de retour n'existe pas.", 2);
    // Out of the menu first: it must never name something that is half deleted.
    fs::rename(place, old);
    write_menu();
    for (const char *name : {"/trial", "/system"})
        if (fs::exists(old + name)) must({"btrfs", "subvolume", "delete", "--recursive", old + name}, "La suppression n'est pas terminée");
    std::error_code none;
    fs::remove_all(old, none);
}

void Store::prune()
{
    unsigned long long free = 0, size = 0;
    const bool crowded = space(top(""), free, size) && size && free * 100 / size < 15;
    for (const auto &id : outdated(states(), crowded ? keep_crowded : keep_usual))
        if (id != place_.state) remove(id);
}

// The menu of GRUB, the list for the window, and no copy of a kernel that nobody needs.
void Store::write_menu()
{
    const auto all = states();
    std::string text;
    for (const auto &state : all) {
        State public_state = state;
        public_state.files.clear();
        if (!public_state.entry.empty()) public_state.entry = {"yes"};
        text += write_about(public_state);
    }
    write_file(public_list, text, 0644);
    chmod(public_list, 0644);
    if (!place_.boot) return;
    write_file(menu_file, menu(all));
    std::set<std::string> used;
    for (const auto &state : all)
        for (const auto &file : state.files) used.insert(file.substr(0, file.find('/')));
    std::error_code none;
    for (const auto &item : fs::directory_iterator(copies, none)) {
        const std::string name = item.path().filename();
        if (is_hash(name) && !used.count(name)) fs::remove_all(item.path(), none);
    }
}

// A system that nothing starts any more. The volumes inside it, such as those of
// containers, are not in any state: a copy only has an empty folder in their place.
// They move to the system that stays.
void Store::discard(const std::string &volume)
{
    if (!fs::exists(top(volume))) return;
    const std::string stays = main_volume();
    for (const auto &line : lines(run({"btrfs", "subvolume", "list", "-o", top(volume)}).out)) {
        const std::string start = " path " + volume + "/";
        const auto at = line.find(start);
        if (at == std::string::npos) continue;
        const std::string inside = line.substr(at + start.size()), target = top(stays + "/" + inside);
        rmdir(target.c_str()); // does nothing when something is in it
        if (access(target.c_str(), F_OK) != 0) std::rename(top(volume + "/" + inside).c_str(), target.c_str());
    }
    // Refuses when a volume is still inside.
    if (run({"btrfs", "subvolume", "delete", top(volume)}).ok()) return;
    fs::rename(top(volume), top("@nexora-kept-" + id_of(std::time(nullptr))));
}

// A volume in a folder, with what a program needs to believe that it is the system.
void Store::open_system(const std::string &volume, const std::string &boot)
{
    const std::string root = std::string(work) + "/root";
    fs::create_directories(root);
    if (::mount(place_.device.c_str(), root.c_str(), "btrfs", MS_NOATIME, ("subvol=/" + volume).c_str()) != 0) throw Error("Impossible d'ouvrir l'état choisi : " + std::string(std::strerror(errno)));
    for (const char *name : {"/dev", "/proc", "/sys", "/run"}) show_in(name, root + name);
    if (!boot.empty()) show_in(boot, root + "/boot");
    ::mount("tmpfs", (root + "/tmp").c_str(), "tmpfs", 0, "mode=1777");
}

void Store::close_system() { umount2((std::string(work) + "/root").c_str(), MNT_DETACH); }

void Store::inside(std::vector<std::string> command, const std::string &failure) const
{
    command.insert(command.begin(), {"chroot", std::string(work) + "/root"});
    must(command, failure);
}

// The kernels in the boot partition must be those of the system that starts. The programs
// of the chosen state make them again, beside the ones in use: until this is over,
// nothing has changed for the PC, and the power may go away.
std::set<std::string> Store::prepare_kernels(const std::string &volume)
{
    const std::string root = std::string(work) + "/root";
    fs::remove_all(ready);
    fs::create_directories(ready);
    // Fixes for the processor, that the images may take from there.
    for (const char *name : {"intel-ucode.img", "amd-ucode.img"})
        if (fs::exists(std::string("/boot/") + name)) keep_file(std::string("/boot/") + name, std::string(ready) + "/" + name);
    open_system(volume, ready);
    std::set<std::string> kernels;
    for (const auto &item : fs::directory_iterator(root + "/usr/lib/modules")) {
        const std::string name = trim(read_file(item.path() / "pkgbase"));
        if (name.empty() || name.find('/') != std::string::npos || !fs::exists(item.path() / "vmlinuz")) continue;
        kernels.insert(name);
        keep_file(item.path() / "vmlinuz", root + "/boot/vmlinuz-" + name);
    }
    if (kernels.empty()) throw Error("L'état choisi n'a pas de noyau.");
    inside({"mkinitcpio", "-P"}, "Les images de démarrage n'ont pas pu être refaites");
    // With Secure Boot, the firmware only starts what the key of this PC has signed. The
    // state may be older than the key.
    if (fs::exists("/var/lib/sbctl/keys/db/db.key")) {
        run({"rm", "-rf", "--", root + "/var/lib/sbctl"});
        must({"cp", "-a", "/var/lib/sbctl", root + "/var/lib/sbctl"}, "La clé Secure Boot n'a pas pu être copiée");
        for (const auto &name : kernels) must({"sbctl", "sign", std::string(ready) + "/vmlinuz-" + name}, "Un noyau n'a pas pu être signé");
    }
    close_system();
    sync();
    return kernels;
}

void Store::install_kernels(const std::set<std::string> &kernels)
{
    std::vector<fs::path> made, strangers;
    for (const auto &item : fs::directory_iterator(ready))
        if (item.path().filename().string().find("-ucode.img") == std::string::npos) made.push_back(item.path());
    for (const auto &path : made) fs::rename(path, fs::path("/boot") / path.filename());
    // A kernel that came later has no drivers in this state: it could not start.
    for (const auto &item : fs::directory_iterator("/boot")) {
        const std::string name = item.path().filename();
        if (name.rfind("vmlinuz-", 0) != 0 || kernels.count(name.substr(8))) continue;
        strangers.push_back(item.path());
        for (const char *end : {".img", "-fallback.img"}) strangers.push_back("/boot/initramfs-" + name.substr(8) + end);
    }
    std::error_code none;
    for (const auto &path : strangers) fs::remove(path, none);
    fs::remove_all(ready, none);
}

void Store::go_back(const std::string &id)
{
    if (place_.mode == Mode::replaced) throw Error("Redémarre d'abord : le PC vient de revenir à un autre état.", 6);
    if (!valid(id) || !fs::exists(top(std::string(folder) + "/" + id + "/system"))) throw Error("Ce point de retour n'existe pas.", 2);
    // Its lock alone says nothing: it also stays after a power cut in the middle.
    if (run({"pgrep", "-x", "pacman"}).ok()) throw Error("Des logiciels sont en train de changer. Attends la fin.", 7);
    const std::string main = main_volume(), place = top(std::string(folder) + "/" + id);
    const auto all = states();
    const auto chosen = std::find_if(all.begin(), all.end(), [&](const State &state) { return state.id == id; });
    const std::string date = chosen == all.end() ? id : date_text(chosen->when);
    // Kernels in the volume itself need nothing: they come and go with it.
    const bool apart = run({"mountpoint", "-q", "/boot"}).ok();

    ask_tidy();
    say_("L'état actuel est gardé aussi…");
    make(main, "avant le retour à l'état du " + date, true);
    for (const char *name : {next, before}) discard(name);
    // Somebody who tries a state may have changed things in it: that is what they keep.
    must({"btrfs", "subvolume", "snapshot", place_.state == id ? place + "/trial" : place + "/system", top(next)}, "L'état choisi n'a pas pu être copié");
    unlock_pacman(top(next));
    std::set<std::string> kernels;
    try {
        say_("Préparation du démarrage…");
        if (apart) kernels = prepare_kernels(next);
    } catch (const Error &problem) {
        close_system();
        std::error_code none;
        fs::remove_all(ready, none);
        discard(next);
        write_menu();
        throw Error(std::string(problem.what()) + " Rien n'a changé.");
    }
    say_("Retour à l'état du " + date + "…");
    // Both names change hands at the same instant: there is always a system to start.
    if (syscall(SYS_renameat2, AT_FDCWD, top(main).c_str(), AT_FDCWD, top(next).c_str(), 2 /* RENAME_EXCHANGE */) != 0)
        throw Error("L'échange n'a pas pu se faire : " + std::string(std::strerror(errno)) + ". Rien n'a changé.");
    if (apart) install_kernels(kernels);
    // The system that is running lives in there: it leaves at the next start.
    fs::rename(top(next), top(before));
    write_file(went_back, "");
    sync();
    // The usual entry has not changed its names. This only brings the others up to date.
    if (place_.boot) {
        try {
            open_system(main, "/boot");
            inside({"grub-mkconfig", "-o", "/boot/grub/grub.cfg"}, "Le menu de démarrage n'a pas pu être refait");
        } catch (const Error &problem) {
            say_(problem.what());
        }
        close_system();
    }
    prune();
    write_menu();
    sync();
}

void Store::tidy()
{
    if (place_.mode == Mode::trial) {
        for (State state : states())
            if (state.id == place_.state && !state.tried) { state.tried = true; save(state); }
        ask_tidy();
        return;
    }
    if (place_.mode != Mode::normal) return;
    for (const char *name : {next, before}) discard(name);
    std::error_code gone;
    fs::remove_all(ready, gone);
    std::vector<fs::path> halves;
    for (const auto &item : fs::directory_iterator(top(folder))) {
        const std::string name = item.path().filename();
        if (name.rfind(".new-", 0) == 0 || name.rfind(".old-", 0) == 0) halves.push_back(item.path());
    }
    for (const auto &path : halves) {
        for (const char *name : {"trial", "system"}) run({"btrfs", "subvolume", "delete", "--recursive", path / name});
        std::error_code none;
        fs::remove_all(path, none);
    }
    for (State state : states()) {
        if (!state.tried) continue;
        const std::string place = top(std::string(folder) + "/" + state.id);
        run({"btrfs", "subvolume", "delete", "--recursive", place + "/trial"});
        must({"btrfs", "subvolume", "snapshot", place + "/system", place + "/trial"}, "La copie d'essai n'a pas pu être refaite");
        unlock_pacman(place + "/trial");
        state.tried = false;
        save(state);
    }
    write_menu();
    unlink(mark);
}

} // namespace nexora::snapshots
