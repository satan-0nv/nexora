#include "shield/judge.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace nexora::shield {

namespace {

constexpr std::uint64_t second = 1000000000ull;
// Eight documents made unreadable by one program within half a minute. Nobody
// does that by hand, and most of the folder is still intact.
constexpr std::size_t enough = 8;
constexpr std::uint64_t window = 30 * second;
constexpr std::uint64_t memory = 120 * second;
// Something that waits a little before it sends the passwords is still the same.
constexpr std::uint64_t secret_memory = 1800 * second;
constexpr std::size_t most_waiting = 512;
// When to look at a file again, after it was opened: a big one takes time.
constexpr std::array<std::uint64_t, 4> delays = {second / 20, second * 3 / 10, second * 3 / 2, second * 5};

bool ends(const std::string &text, const std::string &end) { return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0; }
bool has(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }
bool starts(const std::string &text, const char *with) { return text.rfind(with, 0) == 0; }
std::string base(const std::string &path) { return path.substr(path.rfind('/') + 1); }

std::string extension(const std::string &name)
{
    const auto dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0 || name.size() - dot > 6) return "";
    std::string end = name.substr(dot + 1);
    for (char &c : end) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return end;
}

std::string without_extension(const std::string &name)
{
    const auto dot = name.rfind('.');
    return dot == std::string::npos || dot == 0 ? "" : name.substr(0, dot);
}

const std::map<std::string, Type> &types()
{
    static const std::map<std::string, Type> all = [] {
        std::map<std::string, Type> list;
        for (const char *end : {"txt", "md", "csv", "json", "xml", "html", "htm", "tex", "srt", "ini", "log", "svg", "c", "cpp", "h", "hpp", "py", "js", "ts", "rs", "java", "lua", "sh", "php", "css", "sql", "yml", "yaml", "toml"}) list[end] = Type::text;
        for (const char *end : {"jpg", "jpeg", "png", "gif", "webp", "bmp", "tif", "tiff", "heic", "psd", "xcf", "cr2", "nef"}) list[end] = Type::picture;
        for (const char *end : {"pdf", "doc", "docx", "xls", "xlsx", "ppt", "pptx", "odt", "ods", "odp", "rtf", "epub", "kdbx", "db"}) list[end] = Type::document;
        for (const char *end : {"mp3", "mp4", "mkv", "avi", "mov", "flac", "ogg", "opus", "wav", "m4a", "webm"}) list[end] = Type::media;
        for (const char *end : {"zip", "7z", "rar", "gz", "xz", "zst", "bz2", "tar", "tgz"}) list[end] = Type::archive;
        return list;
    }();
    return all;
}

// A beginning that a real file of some format has. An encrypted one has none.
bool known_beginning(const std::string &head)
{
    using namespace std::string_literals;
    static const std::vector<std::string> all = {"PK"s, "\xD0\xCF\x11\xE0"s, "{\\rtf"s, "\xFF\xD8\xFF"s, "\x89PNG"s, "GIF8"s, "RIFF"s, "BM"s, "II*\0"s, "MM\0*"s, "II\x1A\0"s, "8BPS"s, "gimp xcf"s,
        "ID3"s, "\xFF\xFB"s, "\xFF\xF3"s, "\xFF\xF2"s, "\xFF\xFA"s, "\xFF\xF1"s, "\xFF\xF9"s, "fLaC"s, "OggS"s, "\x1A\x45\xDF\xA3"s, "7z\xBC\xAF"s, "Rar!"s, "\x1F\x8B"s, "\xFD" "7zXZ"s, "\x28\xB5\x2F\xFD"s, "BZh"s,
        "SQLite format 3"s, "wOF2"s, "\x03\xD9\xA2\x9A"s, "\x7F" "ELF"s};
    if (std::any_of(all.begin(), all.end(), [&](const std::string &with) { return head.compare(0, with.size(), with) == 0; })) return true;
    // A PDF may start with a few other bytes; a film says "ftyp" a little later.
    return head.substr(0, 1024).find("%PDF") != std::string::npos || head.compare(4, 4, "ftyp") == 0 || (head.size() > 262 && head.compare(257, 5, "ustar") == 0);
}

// How unpredictable the bytes are, from 0 to 1. Encrypted data is close to 1.
double disorder(const std::string &bytes)
{
    std::array<unsigned, 256> count {};
    for (const char c : bytes) count[static_cast<unsigned char>(c)]++;
    double sum = 0;
    const double size = static_cast<double>(bytes.size());
    for (const unsigned n : count) if (n) sum -= n / size * std::log2(n / size);
    return sum / std::min(8.0, std::log2(size));
}

bool one_of(const std::string &name, std::initializer_list<const char *> list)
{
    return std::any_of(list.begin(), list.end(), [&](const char *item) { return name == item; });
}

// Programs that read their own secrets, whether they come from pacman, from
// Flatpak or from a folder of the person.
bool owner_of(const std::string &secret, const Program &program)
{
    const std::string name = base(program.path);
    if (has(secret, "/.mozilla/") || has(secret, "/firefox/") || has(secret, "/.librewolf/") || has(secret, "/.thunderbird/") || has(secret, "/.zen/"))
        return one_of(name, {"firefox", "firefox-bin", "firefox-esr", "librewolf", "thunderbird", "thunderbird-bin", "waterfox", "zen", "zen-bin", "floorp", "floorp-bin", "firefox.real"});
    if (ends(secret, "/Login Data") || ends(secret, "/Cookies"))
        return one_of(name, {"chrome", "chromium", "brave", "vivaldi-bin", "msedge", "opera", "electron", "helium", "thorium"});
    return false;
}

// Applications keep their own cookies: only those of a browser open accounts.
bool worth_stealing(const std::string &path)
{
    if (ends(path, "/Cookies")) return has(path, "/google-chrome") || has(path, "/chromium/") || has(path, "/BraveSoftware/") || has(path, "/vivaldi") || has(path, "/microsoft-edge") || has(path, "/opera");
    return true;
}

bool startup_place(const std::string &path)
{
    if (has(path, "/.config/autostart/") || has(path, "/.config/systemd/user/")) return true;
    for (const char *end : {"/.bashrc", "/.bash_profile", "/.profile", "/.zshrc", "/.zprofile", "/.config/fish/config.fish", "/.xprofile", "/.ssh/authorized_keys"})
        if (ends(path, end)) return true;
    return false;
}

// What a compiler leaves behind, thousands at a time.
bool build_output(const std::string &name)
{
    static const std::set<std::string> all = {"o", "a", "so", "rlib", "rmeta", "d", "pyc", "class", "obj", "pdb", "wasm", "map"};
    return all.count(extension(name)) != 0;
}

bool passing_place(const std::string &path)
{
    return starts(path, "/tmp/") || starts(path, "/dev/shm/") || starts(path, "/var/tmp/") || has(path, "/Downloads/") || has(path, "/Téléchargements/");
}

void forget_old(std::map<std::string, std::uint64_t> &times, std::uint64_t now)
{
    for (auto item = times.begin(); item != times.end();) item = now > item->second + window ? times.erase(item) : std::next(item);
}

// The name that the document had at first, so that writing it and then renaming it
// is one file and not two.
std::string first_name(const std::string &path, const std::string &name, const std::string &before)
{
    return before.empty() ? path.substr(0, path.rfind('/') + 1) + name : before;
}

const std::vector<std::pair<Kind, const char *>> words = {{Kind::ransom, "ransom"}, {Kind::passwords, "passwords"}, {Kind::remote, "remote"}, {Kind::hidden, "hidden"},
    {Kind::startup, "startup"}, {Kind::driver, "driver"}, {Kind::known, "known"}};

}

const char *word(Kind kind)
{
    for (const auto &[item, text] : words) if (item == kind) return text;
    return "?";
}

std::optional<Kind> kind_of(const std::string &text)
{
    for (const auto &[item, name] : words) if (text == name) return item;
    return std::nullopt;
}

Type type_of(const std::string &name)
{
    const auto found = types().find(extension(name));
    return found == types().end() ? Type::none : found->second;
}

bool spoiled(const std::string &name, const Sample &sample)
{
    if (sample.head.size() < 128 || known_beginning(sample.head)) return false;
    // Compressed text is nearly as random as encrypted text, but its beginning is
    // known and was accepted above.
    if (disorder(sample.head) < (sample.head.size() < 512 ? 0.86 : 0.91)) return false;
    // UTF-16 or an old encoding is still text: it has order. What is left has none.
    return !name.empty();
}

std::vector<std::string> Judge::secrets()
{
    return {"logins.json", "key4.db", "cookies.sqlite", "Login Data", "Cookies", "login.keyring", "Default_keyring.keyring", "kdewallet.kwl", "id_rsa", "id_ed25519", "id_ecdsa", "wallet.dat"};
}

// From the process up to the first program that the person started. A desktop or a
// terminal is not part of it: they would take the blame for everything.
Judge::Chain Judge::follow(const shield_event &event)
{
    Chain chain;
    chain.root = {event.family[0].pid, event.family[0].began};
    for (const auto &item : event.family) {
        const Who who {item.pid, item.began};
        if (who.pid <= 1) break;
        const auto program = eyes_.program(who);
        // The process may be over already. Its parent still tells the story.
        if (!program) continue;
        if (starts(base(program->path), "sshd")) chain.remote = true;
        if (program->host && !chain.program.path.empty()) break;
        chain.root = who;
        chain.program = *program;
        if (!program->system) chain.foreign = true;
        if (program->hidden || (!program->system && passing_place(program->path))) chain.suspicious = true;
        if (program->host) break;
    }
    if (chain.program.path.empty()) chain.program.path = std::string(event.program, strnlen(event.program, sizeof(event.program)));
    return chain;
}

// What started it, or itself, may be over since: that changes the first program of
// the list, but not what is known about the others.
Judge::Suspects::iterator Judge::suspect_of(const shield_event &event)
{
    auto suspect = suspects_.find(follow(event).root);
    for (const auto &item : event.family) if (suspect == suspects_.end()) suspect = suspects_.find({item.pid, item.began});
    return suspect;
}

void Judge::tell(std::vector<Finding> &found, const Who &who, Kind kind, unsigned user, const Program &program, const std::string &about, unsigned files, bool pause, bool kept)
{
    if (!told_.insert({who, kind}).second || eyes_.allowed(program, kind)) return;
    // Stopping the desktop would be worse than the attack.
    found.push_back({kind, who, user, program.path, about, files, pause && !program.host, kept});
}

void Judge::change(const shield_event &event, const Chain &chain, const std::string &path, const std::string &name, const std::string &before, std::vector<Finding> &found)
{
    if (startup_place(path) && chain.suspicious) tell(found, chain.root, Kind::startup, event.user, chain.program, path, 0, false);
    // What programs keep for themselves is not what a ransom is asked for.
    if (has(path, "/.") || name.empty()) return;
    const bool fresh = event.kind == SHIELD_CHANGE && (event.flags & SHIELD_NEW);
    // A new file is ordinary work, except next to a document whose name it took.
    if (fresh && before.empty() && (type_of(name) != Type::none || build_output(name))) return;
    if (waiting_.size() >= most_waiting) waiting_.pop_front();
    waiting_.push_back({path, name, before, event.when, 0, chain.root});
    auto &suspect = suspects_[chain.root];
    suspect.last = event.when;
    suspect.user = event.user;
    suspect.program = chain.program;
}

std::vector<Finding> Judge::see(const shield_event &event)
{
    std::vector<Finding> found;
    const std::string path(event.path, strnlen(event.path, sizeof(event.path)));
    const std::string name(event.name, strnlen(event.name, sizeof(event.name)));
    const std::string other(event.other, strnlen(event.other, sizeof(event.other)));

    switch (event.kind) {
    case SHIELD_CHANGE: {
        if (path.empty()) break;
        const std::string file = base(path);
        // Reading who did it costs more than everything else: only when it matters.
        if (!startup_place(path) && has(path, "/.")) break;
        if (!startup_place(path) && (event.flags & SHIELD_NEW) && type_of(file) != Type::none) break;
        const bool added = type_of(file) == Type::none && type_of(without_extension(file)) != Type::none;
        change(event, follow(event), path, file, added ? path.substr(0, path.rfind('.')) : "", found);
        break;
    }
    case SHIELD_RENAME: {
        if (path.empty()) break;
        const std::string full = path + "/" + name;
        const bool known = type_of(other) != Type::none || type_of(name) != Type::none;
        if (!startup_place(full) && (!known || has(full, "/."))) break;
        change(event, follow(event), full, type_of(other) != Type::none ? other : name, "", found);
        break;
    }
    case SHIELD_DELETE: {
        // Source files come and go by the hundred; photos and letters do not.
        if (const Type type = type_of(name); type == Type::none || type == Type::text) break;
        const auto suspect = suspect_of(event);
        // Deleting alone is ordinary. After strange new files, it is not.
        if (suspect == suspects_.end()) break;
        if (suspect->second.deleted.size() < most_waiting) suspect->second.deleted[path + "/" + name] = event.when;
        ransom(suspect->first, event.when, found);
        break;
    }
    case SHIELD_SECRET: {
        // The same file may also be a document that changes.
        if (path.empty() || !worth_stealing(path)) break;
        const Chain chain = follow(event);
        if (!chain.foreign || chain.program.host || owner_of(path, chain.program)) break;
        const auto self = eyes_.program({event.family[0].pid, event.family[0].began});
        if (self && owner_of(path, *self)) break;
        // SSH reads its keys, whoever starts it.
        if (self && self->system && one_of(base(self->path), {"ssh", "ssh-add", "ssh-agent", "ssh-keygen", "gnome-keyring-daemon", "kwalletd5", "kwalletd6", "gcr-ssh-agent"})) break;
        if (eyes_.allowed(chain.program, Kind::passwords)) break;
        auto &suspect = suspects_[chain.root];
        // Nothing is wrong yet, and nothing is said. But what was read stays here.
        if (!suspect.secret) holds_.push_back({chain.root, true});
        suspect.secret = suspect.last = event.when;
        suspect.about = path;
        suspect.user = event.user;
        suspect.program = chain.program;
        break;
    }
    case SHIELD_CONNECT: {
        const auto suspect = suspect_of(event);
        if (suspect == suspects_.end()) break;
        auto &about = suspect->second;
        if (about.secret) tell(found, suspect->first, Kind::passwords, event.user, about.program, about.about, 0, true, event.flags & SHIELD_KEPT);
        else if (about.hidden && event.when < about.hidden + memory) tell(found, suspect->first, Kind::hidden, event.user, about.program, "", 0, false);
        break;
    }
    case SHIELD_RUN: {
        if (!(event.flags & SHIELD_HIDDEN) || event.user < 1000) break;
        const Who who {event.family[0].pid, event.family[0].began};
        auto &suspect = suspects_[who];
        suspect.hidden = suspect.last = event.when;
        suspect.user = event.user;
        suspect.program = {path.substr(0, path.rfind(" (deleted)")), false, false, true};
        break;
    }
    case SHIELD_SHELL: {
        if (!one_of(base(path), {"bash", "sh", "dash", "zsh", "fish", "ksh", "busybox"})) break;
        const Chain chain = follow(event);
        // A service of the system may answer the network with a shell on purpose:
        // then systemd itself connects them.
        const auto self = eyes_.program({event.family[0].pid, event.family[0].began});
        if (chain.remote || (self && self->system && starts(base(self->path), "systemd"))) break;
        // The shell itself: what started it may be a server that must go on.
        const Who who {event.family[0].pid, event.family[0].began};
        Program program = chain.program;
        program.host = false;
        tell(found, who, Kind::remote, event.user, program, path, 0, true);
        break;
    }
    case SHIELD_MODULE: {
        if (path.empty() || starts(path, "/usr/lib/modules/") || starts(path, "/lib/modules/")) break;
        const Chain chain = follow(event);
        tell(found, {event.family[0].pid, event.family[0].began}, Kind::driver, event.user, chain.program, path, 0, false);
        break;
    }
    case SHIELD_REFUSED: {
        Program program;
        program.path = path;
        tell(found, {event.family[0].pid, event.family[0].began}, Kind::known, event.user, program, path, 0, false);
        break;
    }
    default: break;
    }
    return found;
}

void Judge::ransom(const Who &who, std::uint64_t now, std::vector<Finding> &found)
{
    auto &suspect = suspects_[who];
    if (told_.count({who, Kind::ransom})) return;
    for (auto *times : {&suspect.spoiled, &suspect.copies, &suspect.strange, &suspect.deleted}) forget_old(*times, now);
    auto &gone = suspect.deleted;
    const auto files = [&] {
        const auto taken = static_cast<std::size_t>(std::count_if(suspect.copies.begin(), suspect.copies.end(), [&](const auto &item) { return gone.count(item.first) != 0; }));
        return suspect.spoiled.size() + taken + std::min(suspect.strange.size(), gone.size() - taken);
    };
    if (files() < enough) return;
    // A document that came back was not taken: somebody opened an archive again.
    for (auto item = gone.begin(); item != gone.end();) item = eyes_.exists(item->first) ? gone.erase(item) : std::next(item);
    if (files() >= enough) tell(found, who, Kind::ransom, suspect.user, suspect.program, "", static_cast<unsigned>(files()), true);
}

std::vector<Finding> Judge::tick(std::uint64_t now)
{
    std::vector<Finding> found;
    std::deque<File> later;
    std::set<Who> touched;
    for (auto &file : waiting_) {
        if (now < file.since + delays[static_cast<std::size_t>(file.looks)]) { later.push_back(std::move(file)); continue; }
        const auto sample = eyes_.sample(file.path);
        // Gone. If it was renamed, that is another event.
        if (!sample) continue;
        const bool last = ++file.looks == static_cast<int>(delays.size());
        if (spoiled(file.name, *sample)) {
            auto &suspect = suspects_[file.who];
            // "photo.jpg.locked" next to an intact "photo.jpg" may be a copy that
            // the person asked for. Once the original is gone, it is not.
            const bool named = type_of(file.name) != Type::none, copy = !file.before.empty() && eyes_.exists(file.before);
            const std::string first = first_name(file.path, file.name, file.before);
            if (named || (!file.before.empty() && !copy)) suspect.spoiled[first] = now;
            else if (!copy) suspect.strange[first] = now;
            else if (last) suspect.copies[file.before] = now;
            else { later.push_back(std::move(file)); continue; }
            touched.insert(file.who);
        } else if (!last) later.push_back(std::move(file));
    }
    waiting_ = std::move(later);

    for (const auto &who : touched) ransom(who, now, found);
    for (auto item = suspects_.begin(); item != suspects_.end();) {
        const bool secret = item->second.secret != 0;
        if (now <= item->second.last + (secret ? secret_memory : memory)) { ++item; continue; }
        if (secret) holds_.push_back({item->first, false});
        item = suspects_.erase(item);
    }
    // Old answers would fill the memory of a machine that never stops.
    if (told_.size() > 4096) told_.clear();
    return found;
}

}
