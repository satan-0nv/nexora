#include "snapshots/plan.hpp"

#include "common/text.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
#include <set>

namespace nexora::snapshots {

namespace {

constexpr const char *spaces = " \t";

// The name of the file at the end of a path.
std::string base(const std::string &path) { return path.substr(path.rfind('/') + 1); }

// GRUB ends a quoted name at the first ' and has no way to write one inside.
std::string quoted(std::string text)
{
    std::string result;
    for (const char letter : text) {
        if (letter == '\'') result += "\u2019";
        else if (static_cast<unsigned char>(letter) >= 0x20) result += letter;
    }
    return "'" + result + "'";
}

std::vector<std::string> fields(const std::string &line)
{
    std::vector<std::string> result;
    for (std::size_t at = line.find_first_not_of(spaces); at != std::string::npos;) {
        const auto end = line.find_first_of(spaces, at);
        result.push_back(line.substr(at, end == std::string::npos ? end : end - at));
        at = end == std::string::npos ? end : line.find_first_not_of(spaces, end);
    }
    return result;
}

} // namespace

State read_about(const std::string &text)
{
    State state;
    for (const auto &line : lines(text)) {
        const auto at = line.find('=');
        if (at == std::string::npos) continue;
        const std::string name = line.substr(0, at), value = line.substr(at + 1);
        long number = 0;
        if (name == "id" && valid(value)) state.id = value;
        else if (name == "why") state.why = value;
        else if (name == "when" && nexora::number(value, 0, 2147483647L, number)) state.when = number;
        else if (name == "automatic") state.automatic = value == "1";
        else if (name == "tried") state.tried = value == "1";
        else if (name == "kernel") state.kernel = value;
        else if (name == "entry") state.entry.push_back(value);
        else if (name == "file") state.files.push_back(value);
    }
    return state;
}

std::string write_about(const State &state)
{
    std::string why = state.why;
    std::replace_if(why.begin(), why.end(), [](unsigned char letter) { return letter < 0x20; }, ' ');
    std::string text = "id=" + state.id + "\nwhy=" + why + "\nwhen=" + std::to_string(state.when) + "\nautomatic=" + (state.automatic ? "1" : "0")
        + "\ntried=" + (state.tried ? "1" : "0") + "\nkernel=" + state.kernel + "\n";
    for (const auto &line : state.entry) text += "entry=" + line + "\n";
    for (const auto &file : state.files) text += "file=" + file + "\n";
    return text;
}

bool valid(const std::string &id)
{
    if (id.size() != 15 || id[8] != '-') return false;
    for (std::size_t i = 0; i < id.size(); i++)
        if (i != 8 && !std::isdigit(static_cast<unsigned char>(id[i]))) return false;
    return true;
}

std::string id_of(long long when)
{
    const std::time_t moment = static_cast<std::time_t>(when);
    char text[32];
    std::strftime(text, sizeof text, "%Y%m%d-%H%M%S", std::localtime(&moment));
    return text;
}

std::string date_text(long long when)
{
    const std::time_t moment = static_cast<std::time_t>(when);
    char text[32];
    std::strftime(text, sizeof text, "%d/%m/%Y à %H:%M", std::localtime(&moment));
    return text;
}

Entry daily_entry(const std::string &grub)
{
    Entry entry;
    bool inside = false;
    for (std::size_t begin = 0; begin < grub.size();) {
        auto end = grub.find('\n', begin);
        if (end == std::string::npos) end = grub.size();
        const std::string line = grub.substr(begin, end - begin);
        begin = end + 1;
        const auto parts = fields(line);
        if (parts.empty()) continue;
        if (parts[0] == "menuentry" && line.back() == '{') { entry = {}; inside = true; continue; }
        if (!inside) continue;
        if (parts[0] == "}") {
            // The entries that repair, and those of other systems, are not the daily one.
            if (entry.found() && base(entry.kernel) == "vmlinuz-linux") return entry;
            inside = false;
            continue;
        }
        if (parts[0] == "echo") continue;
        if (parts[0] == "linux" && parts.size() > 1) entry.kernel = parts[1];
        if (parts[0] == "initrd") entry.images.assign(parts.begin() + 1, parts.end());
        entry.lines.push_back(trim(line));
    }
    return {};
}

std::vector<std::string> entry_for(const Entry &daily, const std::string &volume, const std::string &id, const std::vector<std::string> &copies)
{
    std::vector<std::string> result;
    if (!daily.found() || copies.size() != daily.images.size() + 1) return result;
    for (const auto &line : daily.lines) {
        const auto parts = fields(line);
        std::string text = parts[0];
        if (parts[0] == "linux") {
            text += " " + copies[0];
            for (std::size_t i = 2; i < parts.size(); i++)
                if (parts[i].rfind("rootflags=", 0) != 0 && parts[i].rfind("nexora.state=", 0) != 0) text += " " + parts[i];
            text += " rootflags=subvol=" + volume + " nexora.state=" + id;
        } else if (parts[0] == "initrd") {
            for (std::size_t i = 1; i < copies.size(); i++) text += " " + copies[i];
        } else {
            text = line;
        }
        result.push_back(text);
    }
    return result;
}

std::string menu(std::vector<State> states)
{
    std::sort(states.begin(), states.end(), [](const State &a, const State &b) { return a.id > b.id; });
    std::string text;
    for (const auto &state : states) {
        if (state.entry.empty()) continue;
        std::string why = state.why;
        text += "    menuentry " + quoted(date_text(state.when) + (why.empty() ? "" : ", " + why)) + " --class nexora --id nexora-state-" + state.id + " {\n";
        for (const auto &line : state.entry) text += "        " + line + "\n";
        text += "    }\n";
    }
    if (text.empty()) return "";
    return "# Written by nexora-snapshots. Changes made here are lost.\nsubmenu " + quoted("Revenir en arrière") + " --class nexora --id nexora-snapshots {\n" + text + "}\n";
}

std::string reason(const std::vector<std::string> &packages, const std::vector<std::string> &installed)
{
    const std::set<std::string> known(installed.begin(), installed.end());
    std::size_t before = 0;
    for (const auto &name : packages) before += known.count(name);
    if (packages.empty()) return "avant un changement de logiciels";
    // pacman says which packages, but not what happens to them: one that is already there
    // is updated or removed, and both are a change.
    if (packages.size() == 1) return (before ? "avant de changer " : "avant d'installer ") + packages[0];
    if (!before) return "avant d'installer " + packages[0] + " et " + std::to_string(packages.size() - 1) + (packages.size() == 2 ? " autre" : " autres");
    return "avant la mise à jour de " + std::to_string(packages.size()) + " logiciels";
}

std::vector<std::string> outdated(std::vector<State> states, std::size_t keep)
{
    std::vector<std::string> result;
    states.erase(std::remove_if(states.begin(), states.end(), [](const State &state) { return !state.automatic; }), states.end());
    std::sort(states.begin(), states.end(), [](const State &a, const State &b) { return a.id < b.id; });
    keep = std::max<std::size_t>(keep, 1);
    for (std::size_t i = 0; i + keep < states.size(); i++) result.push_back(states[i].id);
    return result;
}

std::string volume_name(std::string root)
{
    while (!root.empty() && root.front() == '/') root.erase(root.begin());
    return root;
}

} // namespace nexora::snapshots
