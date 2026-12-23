#include "vpn/store.hpp"

#include "common/text.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <glib.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nexora::vpn {

namespace {

// One small card per VPN, readable by everyone. No key and no password in here:
// those are in the files of NetworkManager, for root only.
const std::string folder = "/var/lib/nexora-vpn";

class Descriptor {
public:
    explicit Descriptor(int value) : value_(value) {}
    ~Descriptor() { if (value_ >= 0) close(value_); }
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;
    int get() const { return value_; }

private:
    int value_;
};

}

// /run is in memory: a key written there never reaches the disk.
PrivateFolder::PrivateFolder()
{
    char name[] = "/run/nexora-vpn-XXXXXX";
    if (!mkdtemp(name)) throw Error("Impossible de créer un dossier temporaire protégé.");
    path_ = name;
}

PrivateFolder::~PrivateFolder()
{
    std::error_code ignored;
    std::filesystem::remove_all(path_, ignored);
}

std::string read_file(const std::string &path, std::size_t limit)
{
    // O_NONBLOCK, or a named pipe instead of a file would make us wait forever.
    const Descriptor file(open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK));
    struct stat information {};
    if (file.get() < 0 || fstat(file.get(), &information) != 0) throw Error("Fichier introuvable ou illisible : " + path);
    if (!S_ISREG(information.st_mode)) throw Error("Ce n'est pas un fichier : " + path);
    if (static_cast<std::size_t>(information.st_size) > limit) throw Error("Fichier trop gros pour une configuration VPN : " + path);
    std::string text;
    char buffer[4096];
    while (true) {
        const ssize_t count = read(file.get(), buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) throw Error("Lecture impossible : " + path);
        if (count == 0) break;
        text.append(buffer, static_cast<std::size_t>(count));
        if (text.size() > limit) throw Error("Fichier trop gros pour une configuration VPN : " + path);
    }
    // Files saved with the Windows notepad can start with these three bytes.
    if (text.rfind("\xEF\xBB\xBF", 0) == 0) text.erase(0, 3);
    if (text.empty()) throw Error("Ce fichier est vide : " + path);
    if (text.find('\0') != std::string::npos || !g_utf8_validate(text.data(), static_cast<gssize>(text.size()), nullptr))
        throw Error("Ce n'est pas un fichier texte : " + path);
    return text;
}

// Writes next to the file, then swaps: a power cut leaves the old one or the new
// one, never half of it.
void write_file(const std::string &path, const std::string &text, mode_t mode)
{
    std::string temporary = path + ".XXXXXX";
    const Descriptor file(mkostemp(temporary.data(), O_CLOEXEC));
    if (file.get() < 0) throw Error("Écriture impossible : " + path);
    std::size_t done = 0;
    bool good = fchmod(file.get(), mode) == 0;
    while (good && done < text.size()) {
        const ssize_t count = write(file.get(), text.data() + done, text.size() - done);
        if (count < 0 && errno == EINTR) continue;
        good = count > 0;
        if (good) done += static_cast<std::size_t>(count);
    }
    good = good && fsync(file.get()) == 0 && rename(temporary.c_str(), path.c_str()) == 0;
    if (!good) {
        unlink(temporary.c_str());
        throw Error("Écriture impossible : " + path);
    }
}

std::string serialize(const Entry &entry)
{
    std::string text = "uuid=" + entry.uuid + "\nname=" + entry.name + "\nprotocol=" + entry.protocol + "\ndevice=" + entry.device
        + "\nauto=" + (entry.automatic ? "1" : "0") + "\nipv4=" + (entry.ipv4 ? "1" : "0") + "\nipv6=" + (entry.ipv6 ? "1" : "0")
        + "\ndns=" + (entry.dns ? "1" : "0") + "\n";
    int count = 0;
    for (const auto &server : entry.servers)
        text += "server" + std::to_string(++count) + "=" + server.host + " " + std::to_string(server.port) + " " + server.protocol + " " + server.pinned + "\n";
    return text;
}

Entry deserialize(const std::string &text)
{
    auto values = pairs(text);
    Entry entry;
    entry.uuid = values["uuid"];
    entry.name = values["name"];
    entry.protocol = values["protocol"];
    entry.device = values["device"];
    entry.automatic = values["auto"] == "1";
    entry.ipv4 = values["ipv4"] == "1";
    entry.ipv6 = values["ipv6"] == "1";
    entry.dns = values["dns"] == "1";
    for (int i = 1; values.count("server" + std::to_string(i)); i++) {
        const auto parts = split(values["server" + std::to_string(i)], ' ');
        long port = 0;
        if (parts.size() < 3 || !number(parts[1], 1, 65535, port)) throw Error("Fiche VPN abîmée.");
        entry.servers.push_back({parts[0], static_cast<int>(port), parts[2], parts.size() > 3 ? parts[3] : ""});
    }
    if (!g_uuid_string_is_valid(entry.uuid.c_str()) || entry.name.empty() || entry.device.rfind("nxv", 0) != 0 || entry.servers.empty())
        throw Error("Fiche VPN abîmée.");
    return entry;
}

std::vector<Entry> entries()
{
    std::vector<Entry> result;
    std::error_code problem;
    for (const auto &item : std::filesystem::directory_iterator(folder, problem)) {
        if (item.path().extension() != ".conf") continue;
        try {
            result.push_back(deserialize(read_file(item.path(), 65536)));
        } catch (const Error &error) {
            // One damaged card should not hide the others.
            g_printerr("%s : %s\n", item.path().c_str(), error.what());
        }
    }
    std::sort(result.begin(), result.end(), [](const Entry &a, const Entry &b) { return a.name < b.name; });
    return result;
}

void save(const Entry &entry)
{
    std::filesystem::create_directories(folder);
    chmod(folder.c_str(), 0755);
    write_file(folder + "/" + entry.uuid + ".conf", serialize(entry), 0644);
}

void forget(const Entry &entry)
{
    std::error_code ignored;
    std::filesystem::remove(folder + "/" + entry.uuid + ".conf", ignored);
}

std::string free_device(const std::vector<Entry> &known)
{
    for (int i = 0; i < 100; i++) {
        const std::string name = "nxv" + std::to_string(i);
        if (std::none_of(known.begin(), known.end(), [&](const Entry &entry) { return entry.device == name; })) return name;
    }
    throw Error("Trop de VPN enregistrés.");
}

std::string clean_name(const std::string &text)
{
    std::string result;
    for (const char c : text) result += static_cast<unsigned char>(c) < 32 || c == 127 || c == '/' || c == '\\' ? ' ' : c;
    result = trim(result);
    while (result.size() > 60) {
        result.pop_back();
        // Do not cut an accent in two.
        while (!result.empty() && !g_utf8_validate(result.c_str(), -1, nullptr)) result.pop_back();
    }
    while (!result.empty() && (result.front() == '-' || result.front() == '.' || result.front() == ' ')) result.erase(0, 1);
    return result.empty() ? "VPN" : result;
}

}
