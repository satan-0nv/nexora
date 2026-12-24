#include "shield/engine.hpp"

#include "common/text.hpp"

#include <algorithm>
#include <csignal>
#include <ctime>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace nexora::shield {

namespace fs = std::filesystem;

namespace {

struct Stat {
    std::uint32_t parent = 0;
    int terminal = 0;
    unsigned long long began = 0; // in ticks
};

std::string small_file(const std::string &path)
{
    std::ifstream file(path, std::ios::binary);
    std::string text(4096, 0);
    file.read(text.data(), static_cast<std::streamsize>(text.size()));
    text.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, file.gcount())));
    return text;
}

std::optional<Stat> stat_of(std::uint32_t pid)
{
    const std::string text = small_file("/proc/" + std::to_string(pid) + "/stat");
    // The name of the program is in brackets and may contain anything.
    const auto close = text.rfind(')');
    if (close == std::string::npos) return std::nullopt;
    const auto parts = words(text.substr(close + 1));
    if (parts.size() < 20) return std::nullopt;
    Stat result;
    result.parent = static_cast<std::uint32_t>(std::strtoul(parts[1].c_str(), nullptr, 10));
    result.terminal = std::atoi(parts[4].c_str());
    result.began = std::strtoull(parts[19].c_str(), nullptr, 10);
    return result;
}

bool same(const Who &who, const Stat &stat)
{
    static const std::uint64_t tick = 1000000000ull / static_cast<std::uint64_t>(sysconf(_SC_CLK_TCK));
    return who.began / tick == stat.began;
}

std::string link(const std::string &path)
{
    std::error_code problem;
    return fs::read_symlink(path, problem).string();
}

std::string base(const std::string &path) { return path.substr(path.rfind('/') + 1); }
bool starts(const std::string &text, const char *with) { return text.rfind(with, 0) == 0; }

bool host(const std::string &name)
{
    static const std::set<std::string> all = {"systemd", "systemd-executor", "login", "su", "sudo", "runuser", "sshd", "sshd-session", "sddm", "sddm-helper", "lightdm", "gdm", "dbus-daemon", "dbus-broker",
        "plasmashell", "krunner", "kded6", "kwin_wayland", "kwin_x11", "ksmserver", "startplasma-x11", "startplasma-wayland", "xfce4-session", "xfce4-panel", "xfdesktop", "xfce4-appfinder", "xfwm4", "wrapper-2.0",
        "dolphin", "Thunar", "thunar", "nemo", "nautilus", "pcmanfm", "konsole", "xfce4-terminal", "nexora-terminal", "alacritty", "kitty", "foot", "wezterm-gui", "xterm", "tmux", "screen"};
    return all.count(name) != 0;
}

// A program that only reads another one: the other one is what matters.
bool interpreter(const std::string &name)
{
    for (const char *item : {"python", "perl", "ruby", "node", "lua", "php", "bash", "zsh", "fish", "dash"}) if (starts(name, item)) return true;
    return name == "sh" || name == "ksh" || name == "busybox";
}

Program look(std::uint32_t pid, const Stat &stat)
{
    const std::string place = "/proc/" + std::to_string(pid);
    Program program;
    program.path = link(place + "/exe");
    program.hidden = starts(program.path, "/memfd:") || starts(program.path, "/dev/shm/");
    // An update replaced it while it was running.
    if (const auto gone = program.path.rfind(" (deleted)"); gone != std::string::npos && gone + 10 == program.path.size() && !program.hidden) program.path.resize(gone);
    struct stat about {};
    program.system = ::stat((place + "/exe").c_str(), &about) == 0 && about.st_uid == 0 && !(about.st_mode & S_IWOTH) && !program.hidden;
    const std::string name = base(program.path);
    if (!program.system) return program;
    if (host(name)) { program.host = true; return program; }
    if (!interpreter(name)) return program;

    const auto arguments = split(small_file(place + "/cmdline"), '\0');
    std::string script;
    bool inside = false;
    for (std::size_t i = 1; i < arguments.size() && script.empty() && !inside; i++) {
        if (arguments[i] == "-c" || arguments[i] == "-e" || arguments[i] == "-m") inside = true;
        else if (!arguments[i].empty() && arguments[i][0] != '-') script = arguments[i];
    }
    // Written in the command itself: whoever wrote it is the parent.
    if (inside) return program;
    if (script.empty()) {
        const std::string input = link(place + "/fd/0");
        const bool person = starts(input, "/dev/pts/") || starts(input, "/dev/tty");
        // Somebody types in it. Otherwise its orders come from a pipe, as in the
        // "curl | bash" of many web sites, and from nowhere that could be checked.
        if (person && stat.terminal) program.host = true;
        else program.system = false;
        return program;
    }
    if (script[0] != '/') script = (fs::path(link(place + "/cwd")) / script).lexically_normal().string();
    program.path = script;
    program.system = ::stat(script.c_str(), &about) == 0 && about.st_uid == 0;
    return program;
}

long long now_ms() { return g_get_monotonic_time() / 1000; }

}

bool alive(const Who &who)
{
    const auto stat = stat_of(who.pid);
    return stat && same(who, *stat);
}

std::optional<Program> Machine::program(const Who &who)
{
    const long long now = now_ms();
    // One program often makes a hundred events in a row.
    if (const auto found = seen_.find(who); found != seen_.end() && now - found->second.when < 200) return found->second.program;
    if (seen_.size() > 2048) seen_.clear();
    std::optional<Program> result;
    const auto stat = stat_of(who.pid);
    if (stat && same(who, *stat)) {
        result = look(who.pid, *stat);
        // Over, or a part of the kernel.
        if (result->path.empty()) result.reset();
    }
    seen_[who] = {now, result};
    return result;
}

std::optional<Sample> Machine::sample(const std::string &path)
{
    // The name may lead elsewhere by now: no link, no pipe that waits for ever.
    int file = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC | O_NOATIME);
    if (file < 0) file = open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (file < 0) return std::nullopt;
    struct stat about {};
    std::optional<Sample> result;
    if (fstat(file, &about) == 0 && S_ISREG(about.st_mode)) {
        Sample sample;
        sample.size = static_cast<unsigned long long>(about.st_size);
        sample.head.resize(4096);
        const ssize_t got = pread(file, sample.head.data(), sample.head.size(), 0);
        sample.head.resize(got > 0 ? static_cast<std::size_t>(got) : 0);
        result = std::move(sample);
    }
    close(file);
    return result;
}

bool Machine::exists(const std::string &path)
{
    struct stat about {};
    return lstat(path.c_str(), &about) == 0;
}

std::string hash_of(const std::string &path)
{
    // Opening some devices is already an action: first look at what it is.
    const int place = open(path.c_str(), O_PATH | O_CLOEXEC);
    struct stat about {};
    // A program of more than 1 GB would hold everything else.
    const bool plain = place >= 0 && fstat(place, &about) == 0 && S_ISREG(about.st_mode) && about.st_size < (1ll << 30);
    const int file = plain ? open(("/proc/self/fd/" + std::to_string(place)).c_str(), O_RDONLY | O_CLOEXEC) : -1;
    if (place >= 0) close(place);
    if (file < 0) return "";
    std::string result;
    {
        GChecksum *sum = g_checksum_new(G_CHECKSUM_SHA256);
        std::vector<unsigned char> part(1 << 16);
        ssize_t got;
        while ((got = read(file, part.data(), part.size())) > 0) g_checksum_update(sum, part.data(), got);
        if (got == 0) result = g_checksum_get_string(sum);
        g_checksum_free(sum);
    }
    close(file);
    return result;
}

void Machine::load(const std::string &folder)
{
    file_ = folder + "/allowed";
    std::ifstream file(file_);
    for (std::string line; std::getline(file, line);) {
        const auto parts = split(line, '\t');
        if (parts.size() != 3) continue;
        if (const auto kind = kind_of(parts[0])) yes_.push_back({*kind, from_uri(parts[1]), parts[2]});
    }
}

bool Machine::allowed(const Program &program, Kind kind)
{
    for (const auto &yes : yes_)
        // The same name with another content is another program.
        if (yes.kind == kind && yes.path == program.path && yes.hash == hash_of(program.path)) return true;
    return false;
}

void Machine::allow(const std::string &program, Kind kind)
{
    const std::string hash = hash_of(program);
    if (hash.empty()) return;
    yes_.push_back({kind, program, hash});
    std::ofstream(file_, std::ios::app) << word(kind) << '\t' << to_uri(program) << '\t' << hash << '\n';
}

namespace {

void send_to(const Who &who, int signal)
{
    // This handle stays on the same process, even if its number is used again.
    const int handle = static_cast<int>(syscall(SYS_pidfd_open, who.pid, 0));
    if (handle < 0) return;
    if (alive(who)) syscall(SYS_pidfd_send_signal, handle, signal, nullptr, 0);
    close(handle);
}

}

void signal_tree(const Who &who, int signal)
{
    // Reading all of /proc takes a few milliseconds. The one that gives the orders
    // comes first.
    send_to(who, signal);
    std::set<std::uint32_t> done;
    // A program may start another one while it is being stopped: look again.
    for (int turn = 0; turn < 4; turn++) {
        std::map<std::uint32_t, std::pair<std::uint32_t, Who>> all;
        std::error_code problem;
        for (const auto &item : fs::directory_iterator("/proc", problem)) {
            long pid = 0;
            if (!number(item.path().filename().string(), 2, 4194304, pid)) continue;
            if (const auto stat = stat_of(static_cast<std::uint32_t>(pid))) all[static_cast<std::uint32_t>(pid)] = {stat->parent, {static_cast<std::uint32_t>(pid), stat->began}};
        }
        std::vector<std::uint32_t> tree;
        if (alive(who)) tree.push_back(who.pid);
        for (std::size_t i = 0; i < tree.size(); i++)
            for (const auto &[pid, about] : all) if (about.first == tree[i] && pid != tree[i]) tree.push_back(pid);
        bool fresh = false;
        for (const auto pid : tree) {
            if (pid == static_cast<std::uint32_t>(getpid()) || !done.insert(pid).second) continue;
            send_to(all[pid].second, signal);
            fresh = true;
        }
        if (!fresh) return;
    }
}

}
