#include "backup/plan.hpp"

#include "common/text.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>

namespace nexora::backup {

namespace {

const std::vector<std::string> usable = {"ext4", "ext3", "ext2", "btrfs", "xfs", "f2fs", "exfat", "ntfs", "ntfs3", "vfat"};

// Parts of a disk that Windows and the firmware keep for themselves.
const std::vector<std::string> reserved = {
    "c12a7328-f81f-11d2-ba4b-00a0c93ec93b", // EFI
    "e3c9e316-0b5c-4db8-817d-f92df00215ae", // Microsoft reserved
    "de94bba4-06d1-4d40-a16a-bfd50179d6ac", // Windows recovery
    "0xef", "0x27",
};

template <typename List>
bool has(const List &list, const std::string &value) { return std::find(list.begin(), list.end(), value) != list.end(); }

std::vector<std::string> places(const Json &item)
{
    std::vector<std::string> result;
    for (const auto &place : item["mountpoints"].list)
        if (!place.words().empty()) result.push_back(place.words());
    return result;
}

// Does the running system, or the folder of this person, live on this disk?
bool ours(const Json &item, const std::string &home)
{
    static const std::vector<std::string> system = {"/", "/home", "/boot", "/boot/efi", "/efi", "/usr", "/var", "[SWAP]"};
    for (const auto &place : places(item))
        if (has(system, place) || home == place || home.rfind(place + "/", 0) == 0) return true;
    for (const auto &child : item["children"].list)
        if (ours(child, home)) return true;
    return false;
}

void collect(const Json &item, const std::string &model, bool removable, std::vector<Drive> &result)
{
    const std::string kind = lower(item["fstype"].words());
    if (has(usable, kind) && !item["uuid"].words().empty() && !has(reserved, lower(item["parttype"].words())) && !item["ro"].yes()) {
        Drive drive;
        drive.device = item["path"].words();
        drive.uuid = item["uuid"].words();
        drive.kind = kind;
        drive.size = item["size"].whole();
        drive.removable = removable;
        drive.label = trim(item["label"].words());
        if (drive.label.empty()) drive.label = model.empty() ? "Disque sans nom" : model;
        const auto where = places(item);
        if (!where.empty()) {
            drive.place = where.front();
            if (item["fsavail"].kind != Json::Kind::none) drive.free = item["fsavail"].whole();
        }
        // Too small for anybody's documents: the small parts that some tools leave.
        if (drive.size >= 1'000'000'000) result.push_back(std::move(drive));
    }
    for (const auto &child : item["children"].list) collect(child, model, removable, result);
}

}

std::vector<Drive> read_drives(const Json &answer, const std::string &home)
{
    std::vector<Drive> result;
    for (const auto &disk : answer["blockdevices"].list) {
        if (ours(disk, home)) continue;
        const std::string bus = disk["tran"].words();
        collect(disk, trim(disk["model"].words()), disk["rm"].yes() || disk["hotplug"].yes() || bus == "usb" || bus == "mmc", result);
    }
    // A drive that can be unplugged comes first: a virus cannot reach it in a drawer.
    std::stable_sort(result.begin(), result.end(), [](const Drive &a, const Drive &b) { return a.removable > b.removable; });
    return result;
}

Settings read_settings(const std::string &text)
{
    Settings result;
    for (const auto &line : lines(text)) {
        const auto at = line.find('=');
        if (at == std::string::npos) continue;
        const std::string name = line.substr(0, at), value = unescape(line.substr(at + 1));
        if (name == "drive") result.uuid = value;
        else if (name == "label") result.label = value;
        else if (name == "folder") result.folder = value;
        else if (name == "password") result.secret = value == "1";
        else if (name == "automatic") result.automatic = value == "1";
        else if (name == "keep" && !value.empty() && value[0] == '/') result.keep.push_back(value);
        else if (name == "leave" && !value.empty() && value[0] == '/') result.leave.push_back(value);
    }
    // Written by hand, this could point out of the drive.
    if (result.folder.empty() || result.folder[0] == '/' || result.folder.find("..") != std::string::npos) result.uuid.clear();
    return result;
}

std::string write_settings(const Settings &settings)
{
    std::string text = "drive=" + escape(settings.uuid) + "\nlabel=" + escape(settings.label) + "\nfolder=" + escape(settings.folder)
        + "\npassword=" + (settings.secret ? "1" : "0") + "\nautomatic=" + (settings.automatic ? "1" : "0") + "\n";
    for (const auto &path : settings.keep) text += "keep=" + escape(path) + "\n";
    for (const auto &path : settings.leave) text += "leave=" + escape(path) + "\n";
    return text;
}

Last read_last(const std::string &text)
{
    Last result;
    auto values = pairs(text);
    const auto read = [&](const char *name) {
        long long value = 0;
        return std::sscanf(values[name].c_str(), "%lld", &value) == 1 && value > 0 ? value : 0;
    };
    result.when = read("when");
    result.bytes = read("bytes");
    result.added = read("added");
    result.files = static_cast<long>(read("files"));
    result.skipped = static_cast<long>(read("skipped"));
    result.problem = unescape(values["problem"]);
    return result;
}

std::string write_last(const Last &last)
{
    return "when=" + std::to_string(last.when) + "\nfiles=" + std::to_string(last.files) + "\nbytes=" + std::to_string(last.bytes) + "\nadded=" + std::to_string(last.added)
        + "\nskipped=" + std::to_string(last.skipped) + "\nproblem=" + escape(last.problem) + "\n";
}

bool read_step(const Json &line, Step &step)
{
    if (line["message_type"].words() != "status") return false;
    // Both words are for the same thing: one when saving, the other when restoring.
    step.files = std::max(line["files_done"].whole(), line["files_restored"].whole());
    step.bytes = std::max(line["bytes_done"].whole(), line["bytes_restored"].whole());
    step.all_files = line["total_files"].whole();
    step.all_bytes = line["total_bytes"].whole();
    // The total grows while restic still counts: never say 100 % before the end.
    step.percent = std::clamp(static_cast<int>(line["percent_done"].number * 100), 0, 99);
    return true;
}

std::string literal(const std::string &path)
{
    std::string result;
    for (const char letter : path) {
        if (letter == '*' || letter == '?' || letter == '[' || letter == '\\') result += '\\';
        result += letter;
    }
    return result;
}

std::vector<std::string> left_out(const std::string &home, const std::vector<std::string> &chosen)
{
    const std::string base = literal(home);
    std::vector<std::string> result;
    // Caches, the bin, and games: Steam downloads them again. The saved games are
    // elsewhere (compatdata, userdata) and stay in the backup.
    for (const char *path : {"/.cache", "/.local/share/Trash", "/.local/share/baloo", "/.thumbnails", "/.xsession-errors*", "/.local/share/gvfs-metadata",
             "/.local/share/Steam/steamapps/common", "/.local/share/Steam/steamapps/shadercache", "/.local/share/Steam/steamapps/downloading", "/.local/share/Steam/steamapps/temp",
             "/.var/app/*/cache", "/.config/*/Cache", "/.config/*/*/Cache", "/.config/**/Code Cache", "/.config/**/GPUCache", "/.config/**/CacheStorage"})
        result.push_back(base + path);
    for (const auto &path : chosen) result.push_back(literal(path));
    return result;
}

std::string unit_of(const std::string &uuid)
{
    std::string result = "dev-disk-by\\x2duuid-";
    for (const unsigned char letter : uuid) {
        if ((letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') || letter == ':' || letter == '_' || letter == '.') result += static_cast<char>(letter);
        else {
            char code[8];
            std::snprintf(code, sizeof code, "\\x%02x", static_cast<unsigned>(letter));
            result += code;
        }
    }
    return result + ".device";
}

std::string folder_of(const std::string &computer, const std::string &person)
{
    std::string name = lower(computer) + "-" + person;
    // The drive may be one of Windows, that refuses some letters.
    for (char &letter : name)
        if (static_cast<unsigned char>(letter) <= ' ' || std::string("<>:\"/\\|?*").find(letter) != std::string::npos) letter = '_';
    return "NEXORA-Sauvegarde/" + name;
}

std::string explain(int code, const std::string &messages)
{
    const std::string text = lower(messages);
    const auto says = [&](const char *words) { return text.find(words) != std::string::npos; };
    if (says("no space left")) return "Le disque est plein. Libère de la place dessus, ou choisis un disque plus grand.";
    if (says("read-only file system")) return "Le disque refuse l'écriture. S'il vient d'un PC sous Windows, éjecte-le proprement depuis Windows, puis réessaie.";
    if (says("input/output error") || says("no such device") || says("stale file handle") || says("transport endpoint"))
        return "Le disque ne répond plus. S'il a été débranché, rebranche-le et recommence : les versions déjà faites sont intactes.";
    if (code == 12 || says("wrong password")) return "Le mot de passe n'est pas le bon.";
    if (code == 11 || says("already locked")) return "Une autre sauvegarde se sert de ce disque en ce moment.";
    if (code == 10 || says("does not exist") || says("is there a repository")) return "La sauvegarde n'est plus sur ce disque.";
    if (code == 127) return "Il manque le programme restic. Mets NEXORA à jour, puis réessaie.";
    if (code == 130 || code == 128) return "Arrêté avant la fin. Les versions déjà faites sont intactes.";
    // The last thing it said is the reason, without the words around it.
    std::string last;
    for (const auto &line : lines(messages)) {
        const std::string clean = trim(line);
        if (!clean.empty()) last = clean;
    }
    if (last.rfind("Fatal: ", 0) == 0) last = last.substr(7);
    return last.empty() ? "La sauvegarde a échoué." : "La sauvegarde a échoué : " + last.substr(0, 300);
}

std::string size_text(long long bytes)
{
    const char *const units[] = {"octets", "Ko", "Mo", "Go", "To"};
    double value = static_cast<double>(std::max(bytes, 0LL));
    int unit = 0;
    while (value >= 999.5 && unit < 4) { value /= 1000; unit++; }
    char text[48];
    std::snprintf(text, sizeof text, unit == 0 || value >= 99.5 ? "%.0f %s" : "%.1f %s", value, units[unit]);
    std::string result = text;
    if (const auto at = result.find('.'); at != std::string::npos) result[at] = ',';
    if (const auto at = result.find(",0 "); at != std::string::npos) result.erase(at, 2);
    return result;
}

std::string when_text(long long when, long long now)
{
    if (when <= 0) return "jamais";
    const std::time_t then = static_cast<std::time_t>(when), today = static_cast<std::time_t>(now);
    const std::tm a = *std::localtime(&then), b = *std::localtime(&today);
    const auto day = [](const std::tm &moment) {
        return std::chrono::sys_days(std::chrono::year(moment.tm_year + 1900) / (moment.tm_mon + 1) / moment.tm_mday);
    };
    const auto days = (day(b) - day(a)).count();
    char text[32];
    std::strftime(text, sizeof text, days >= 0 && days < 2 ? "%H:%M" : "%d/%m/%Y", &a);
    if (days == 0) return std::string("aujourd'hui à ") + text;
    if (days == 1) return std::string("hier à ") + text;
    if (days > 1 && days < 31) return "il y a " + std::to_string(days) + " jours";
    return std::string("le ") + text;
}

std::string escape(const std::string &text)
{
    std::string result;
    for (const char letter : text) {
        if (letter == '\\') result += "\\\\";
        else if (letter == '\n') result += "\\n";
        else if (letter == '\r') result += "\\r";
        else if (letter == '\t') result += "\\t";
        else result += letter;
    }
    return result;
}

std::string unescape(const std::string &text)
{
    std::string result;
    for (std::size_t i = 0; i < text.size(); i++) {
        if (text[i] != '\\' || i + 1 == text.size()) { result += text[i]; continue; }
        const char letter = text[++i];
        result += letter == 'n' ? '\n' : letter == 'r' ? '\r' : letter == 't' ? '\t' : letter;
    }
    return result;
}

}
