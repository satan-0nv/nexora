#include "security/usb.hpp"

#include "common/process.hpp"
#include "common/text.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <map>
#include <set>

namespace nexora::security {

namespace fs = std::filesystem;

namespace {

std::string read(const fs::path &path)
{
    std::ifstream file(path, std::ios::binary);
    return trim(std::string {std::istreambuf_iterator<char>(file), {}});
}

bool write(const fs::path &path, const std::string &text)
{
    std::ofstream file(path, std::ios::binary);
    file << text;
    file.close();
    return !file.fail();
}

// "1-2:1.0" is the first function of the device "1-2".
std::string owner(const std::string &interface) { return interface.substr(0, interface.find(':')); }

}

std::string harmless(const std::string &text, std::size_t limit)
{
    std::string result;
    for (const char c : text) {
        const bool fine = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '+';
        if (fine) result += c;
        else if (!result.empty() && result.back() != ' ') result += ' ';
    }
    return trim(result.substr(0, limit));
}

std::string UsbGuard::attribute(const std::string &device, const char *name) const { return read(places_.devices / device / name); }

bool UsbGuard::enabled() const
{
    std::error_code problem;
    return fs::exists(places_.settings / "usb-block", problem);
}

bool UsbGuard::storage(const std::string &interface) const
{
    if (attribute(interface, "bInterfaceClass") == "08") return true;
    // Some old sticks and card readers do not say that they are storage. The
    // driver that the kernel chose for them gives it away.
    std::error_code problem;
    const std::string driver = fs::read_symlink(places_.devices / interface / "driver", problem).filename().string();
    return driver == "usb-storage" || driver == "uas" || driver.rfind("ums-", 0) == 0;
}

// Cutting the disk that the system runs from would freeze the PC.
bool UsbGuard::in_use(const std::string &interface) const
{
    std::error_code problem;
    const fs::path real = fs::canonical(places_.devices / interface, problem);
    if (problem) return false;
    for (fs::recursive_directory_iterator item(real, fs::directory_options::skip_permission_denied, problem), end; !problem && item != end; item.increment(problem)) {
        if (item->path().parent_path().filename() != "block" || item->is_symlink()) continue;
        item.disable_recursion_pending();
        // lsblk also goes through encryption and volumes, down to the mount points.
        const auto found = run({"lsblk", "--noheadings", "--raw", "--output", "MOUNTPOINTS", "/dev/" + item->path().filename().string()});
        if (found.ok() && !trim(found.out).empty()) return true;
    }
    return false;
}

void UsbGuard::authorize(const std::string &interface, bool yes) const
{
    if (!write(places_.devices / interface / "authorized", yes ? "1" : "0"))
        throw Error(yes ? "Le noyau a refusé d'autoriser cet appareil." : "Le noyau a refusé de bloquer cet appareil.");
    // The kernel does not look for a driver again by itself.
    if (yes) write(places_.probe, interface);
}

std::vector<Stick> UsbGuard::present() const
{
    std::map<std::string, Stick> found;
    std::error_code problem;
    for (const auto &item : fs::directory_iterator(places_.devices, problem)) {
        const std::string interface = item.path().filename().string(), device = owner(interface);
        if (interface == device) continue;
        const bool closed = attribute(interface, "authorized") == "0";
        if (!closed && !storage(interface)) continue;
        Stick &stick = found[device];
        stick.key = harmless(attribute(device, "idVendor"), 4) + ":" + harmless(attribute(device, "idProduct"), 4) + ":";
        for (const char c : harmless(attribute(device, "serial"), 128)) stick.key += c == ' ' ? '_' : c;
        stick.name = harmless(attribute(device, "manufacturer") + " " + attribute(device, "product"));
        if (stick.name.empty()) stick.name = "Appareil sans nom";
        stick.interfaces.push_back(interface);
        stick.plugged = true;
        stick.blocked = stick.blocked || closed;
    }
    std::vector<Stick> result;
    for (auto &[device, stick] : found) result.push_back(std::move(stick));
    return result;
}

std::vector<Stick> UsbGuard::remembered() const
{
    std::vector<Stick> result;
    for (const auto &line : lines(read(places_.settings / "usb-allowed"))) {
        const auto parts = split(line, '\t');
        if (parts.size() != 2 || line.front() == '#') continue;
        Stick stick;
        stick.key = parts[0];
        stick.name = parts[1];
        stick.allowed = true;
        result.push_back(stick);
    }
    return result;
}

void UsbGuard::remember(const std::vector<Stick> &list) const
{
    std::string text = "# USB sticks allowed on this PC. Changed by: nexora-security usb\n";
    for (const auto &stick : list) text += stick.key + "\t" + stick.name + "\n";
    fs::create_directories(places_.settings);
    // All or nothing: a power cut must not leave half a list.
    const fs::path file = places_.settings / "usb-allowed", next = places_.settings / "usb-allowed.new";
    if (!write(next, text)) throw Error("La liste des clés autorisées n'a pas pu être enregistrée.");
    fs::rename(next, file);
}

std::vector<Stick> UsbGuard::sticks() const
{
    auto result = present();
    for (const auto &known : remembered()) {
        bool here = false;
        for (auto &stick : result)
            if (stick.key == known.key) here = stick.allowed = true;
        if (!here) result.push_back(known);
    }
    return result;
}

// What is plugged in right now stays allowed: it can be the disk of the system,
// or one that is only mounted later.
std::vector<Stick> UsbGuard::turn_on()
{
    auto list = remembered();
    std::vector<Stick> added;
    if (!enabled()) {
        std::set<std::string> known;
        for (const auto &stick : list) known.insert(stick.key);
        for (const auto &stick : present())
            if (known.insert(stick.key).second) added.push_back(stick);
        list.insert(list.end(), added.begin(), added.end());
    }
    remember(list);
    if (!write(places_.settings / "usb-block", "")) throw Error("Le blocage n'a pas pu être enregistré.");
    return added;
}

void UsbGuard::turn_off()
{
    std::error_code problem;
    fs::remove(places_.settings / "usb-block", problem);
    if (problem) throw Error("Le blocage n'a pas pu être retiré.");
    for (const auto &stick : present())
        for (const auto &interface : stick.interfaces)
            if (attribute(interface, "authorized") == "0") authorize(interface, true);
}

Stick UsbGuard::allow(const std::string &key)
{
    const auto here = present();
    const auto found = std::find_if(here.begin(), here.end(), [&](const Stick &stick) { return stick.key == key; });
    if (found == here.end()) throw Error("Cette clé n'est pas branchée. Branche-la, puis regarde : nexora-security usb");
    auto list = remembered();
    if (std::none_of(list.begin(), list.end(), [&](const Stick &stick) { return stick.key == key; })) {
        list.push_back(*found);
        remember(list);
    }
    // Two sticks without a serial number can share the same key.
    for (const auto &stick : here)
        for (const auto &interface : stick.interfaces)
            if (stick.key == key && attribute(interface, "authorized") == "0") authorize(interface, true);
    return *found;
}

bool UsbGuard::forget(const std::string &key)
{
    auto list = remembered();
    const auto before = list.size();
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Stick &stick) { return stick.key == key; }), list.end());
    if (list.size() == before) throw Error("Cette clé n'est pas dans la liste.");
    remember(list);
    bool busy = false;
    if (!enabled()) return busy;
    for (const auto &stick : present())
        for (const auto &interface : stick.interfaces) {
            if (stick.key != key || attribute(interface, "authorized") == "0") continue;
            if (in_use(interface)) busy = true;
            else authorize(interface, false);
        }
    return busy;
}

std::string UsbGuard::plugged(const std::string &interface)
{
    if (!enabled() || interface.find(':') == std::string::npos || interface.find('/') != std::string::npos) return "";
    if (!storage(interface) || attribute(interface, "authorized") != "1") return "";
    for (const auto &stick : sticks()) {
        if (std::find(stick.interfaces.begin(), stick.interfaces.end(), interface) == stick.interfaces.end()) continue;
        if (stick.allowed || in_use(interface)) return "";
        authorize(interface, false);
        return stick.name;
    }
    return "";
}

std::string sticks_to_machine(bool enabled, const std::vector<Stick> &sticks)
{
    std::string text = enabled ? "on\n" : "off\n";
    for (const auto &stick : sticks)
        text += stick.key + "\t" + (stick.plugged ? "1" : "0") + "\t" + (stick.blocked ? "1" : "0") + "\t" + (stick.allowed ? "1" : "0") + "\t" + stick.name + "\n";
    return text;
}

std::vector<Stick> sticks_from_machine(const std::string &text, bool &enabled)
{
    std::vector<Stick> result;
    enabled = text.rfind("on\n", 0) == 0;
    for (const auto &line : lines(text)) {
        const auto parts = split(line, '\t');
        if (parts.size() != 5) continue;
        Stick stick;
        stick.key = parts[0];
        stick.plugged = parts[1] == "1";
        stick.blocked = parts[2] == "1";
        stick.allowed = parts[3] == "1";
        stick.name = parts[4];
        result.push_back(stick);
    }
    return result;
}

}
