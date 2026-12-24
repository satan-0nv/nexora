#include "antivirus/engine.hpp"

#include "common/text.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <iterator>
#include <regex>

// ClamAV knows files. On Linux the trouble is often a single line that starts
// with the session, and that no signature describes. These few rules look for
// what an ordinary program never does. They only point: a person decides.
namespace nexora::antivirus {

namespace fs = std::filesystem;

std::string strange_command(const std::string &command)
{
    const std::string text = trim(command);
    if (text.empty() || text[0] == '#') return "";
    // The rules below are slow on long lines, and a very long line is also a way to
    // hide something. So we first look for the words they need, which is quick, and
    // only read what is around them.
    const char *const signs[] = {"curl", "wget", "base64", "/dev/tcp/", "/dev/udp/", "nc ", "ncat ", "netcat ", "LD_PRELOAD", "/tmp/", "/dev/shm/"};
    if (constexpr std::size_t piece = 1024; text.size() > piece) {
        for (const std::string sign : signs) {
            auto at = text.find(sign);
            for (int count = 0; at != std::string::npos && count < 100; at = text.find(sign, at + sign.size()), count++)
                if (const std::string why = strange_command("x " + text.substr(at < 64 ? 0 : at - 64, piece - 2)); !why.empty()) return why;
        }
        return "";
    }
    if (std::none_of(std::begin(signs), std::end(signs), [&](const char *sign) { return text.find(sign) != std::string::npos; })) return "";
    using std::regex;
    static const auto rule = [](const char *pattern) { return regex(pattern, regex::ECMAScript | regex::optimize); };
    static const regex download = rule(R"((curl|wget)\b([^;&]|&(?!&))*\|\s*(sudo\s+)?(\S*/)?(ba|z|da|k)?(sh|python3?|perl|ruby)\b)");
    static const regex fetched = rule(R"((ba|z|da)?sh\s+(-c\s+)?["']?(<\(|\$\()\s*(curl|wget)\b)");
    static const regex hidden = rule(R"(base64\s+(-d|-D|--decode)\b[^;&]*\|\s*(\S*/)?((ba|z|da|k)?sh|python3?|perl)\b)");
    static const regex door = rule(R"(/dev/(tcp|udp)/\S+/\d+|\b(nc|ncat|netcat)\b[^|;&]*\s(-\w*[ec]|--exec|--sh-exec)\b)");
    static const regex launched = rule(R"(((^|[;&|(]\s*)((\.|source)\s+["']?)?|(^|\s)(exec|nohup|setsid|sh|bash|python3?|perl)\s+(-\w+\s+)*["']?)(/tmp|/var/tmp|/dev/shm)/)");
    static const regex preload = rule(R"(\bLD_PRELOAD=["']?(/tmp|/var/tmp|/dev/shm|/home|\$HOME|~))");
    if (std::regex_search(text, download) || std::regex_search(text, fetched)) return "télécharge un programme et le lance aussitôt";
    if (std::regex_search(text, hidden)) return "lance un texte caché (base64)";
    if (std::regex_search(text, door)) return "donne la main à un autre ordinateur";
    if (std::regex_search(text, preload)) return "se glisse dans tous les autres programmes (LD_PRELOAD)";
    if (std::regex_search(text, launched)) return "lance un programme rangé dans un dossier temporaire";
    return "";
}

namespace {

// Files where each line is a command, and files where only some lines are.
void look(const fs::path &path, bool script, std::vector<Find> &result)
{
    std::error_code problem;
    if (!fs::is_regular_file(path, problem) || fs::file_size(path, problem) > 1024 * 1024) return;
    std::ifstream file(path);
    for (std::string line; std::getline(file, line);) {
        std::string command = trim(line);
        if (!script) {
            const auto equal = command.find('=');
            if (equal == std::string::npos || (command.rfind("Exec", 0) != 0 && command.rfind("Environment", 0) != 0)) continue;
            command = trim(command.substr(equal + 1));
            // systemd puts signs in front of a command: "-/usr/bin/x" may fail.
            while (!command.empty() && std::string("-@+!:").find(command[0]) != std::string::npos) command.erase(0, 1);
        }
        const std::string why = strange_command(command);
        if (why.empty()) continue;
        result.push_back({path.string(), why});
        return;
    }
}

void look_below(const fs::path &folder, bool script, std::vector<Find> &result)
{
    std::error_code problem;
    for (fs::recursive_directory_iterator item(folder, fs::directory_options::skip_permission_denied, problem), end; !problem && item != end; item.increment(problem)) {
        const std::string kind = item->path().extension().string();
        if (script || kind == ".desktop" || kind == ".service" || kind == ".conf") look(item->path(), script, result);
    }
}

}

std::vector<Find> strange_starts()
{
    std::vector<Find> result;
    const fs::path home = g_get_home_dir(), settings = g_get_user_config_dir();
    for (const char *name : {".bashrc", ".bash_profile", ".bash_login", ".profile", ".zshrc", ".zprofile", ".xprofile", ".xinitrc", ".xsession"}) look(home / name, true, result);
    look(settings / "fish" / "config.fish", true, result);
    look_below(settings / "plasma-workspace" / "env", true, result);
    look_below(settings / "autostart", false, result);
    look_below(settings / "systemd" / "user", false, result);
    look_below("/etc/xdg/autostart", false, result);
    look_below("/etc/systemd/system", false, result);
    look_below("/etc/profile.d", true, result);
    look("/etc/profile", true, result);
    look("/etc/crontab", true, result);
    look_below("/etc/cron.d", true, result);

    std::error_code problem;
    if (fs::exists("/etc/ld.so.preload", problem) && fs::file_size("/etc/ld.so.preload", problem) > 0)
        result.push_back({"/etc/ld.so.preload", "charge un fichier dans tous les programmes"});

    // Programs that run from memory or from a temporary folder. An AppImage does
    // that too, in a folder with a name of its own.
    for (const auto &item : fs::directory_iterator("/proc", problem)) {
        std::error_code closed;
        const std::string program = fs::read_symlink(item.path() / "exe", closed).string();
        if (closed) continue;
        const auto from = [&](const char *folder) { return program.rfind(folder, 0) == 0; };
        if (from("/dev/shm/") || from("/var/tmp/") || (from("/tmp/") && !from("/tmp/.mount_"))) result.push_back({program, "tourne en ce moment depuis un dossier temporaire"});
    }
    std::sort(result.begin(), result.end(), [](const Find &a, const Find &b) { return a.path != b.path ? a.path < b.path : a.name < b.name; });
    result.erase(std::unique(result.begin(), result.end(), [](const Find &a, const Find &b) { return a.path == b.path && a.name == b.name; }), result.end());
    return result;
}

}
