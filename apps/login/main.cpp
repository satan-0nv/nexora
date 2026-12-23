// The login screen belongs to everybody, so changing it asks for the password of
// an administrator. This is the only part that runs with those rights: it takes a
// few known words, a colour or the bytes of a picture, and checks all of them. It
// never opens a file chosen by the person: with a link to a secret file, the login
// screen would show it, or let anybody read the copy.

#include "common/text.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <gio/gio.h>
#include <iostream>
#include <iterator>
#include <map>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

namespace fs = std::filesystem;
using nexora::Error;

const char *const lightdm_file = "/etc/lightdm/lightdm-gtk-greeter.conf.d/90-nexora-settings.conf";
const char *const lightdm_own = "/etc/lightdm/lightdm-gtk-greeter.conf";
const char *const lightdm_shipped = "/etc/xdg/lightdm/lightdm-gtk-greeter.conf.d/50-nexora.conf";
// The Breeze theme of SDDM reads this one through a link in its folder.
const char *const sddm_file = "/etc/nexora/login.conf";
const char *const pictures = "/var/lib/nexora-login";
const char *const shipped_picture = "/usr/share/backgrounds/nexora/nexora-green.jpg";
constexpr std::size_t largest = 25 * 1024 * 1024;

const char *const help =
    "NEXORA Login : l'écran de connexion.\n"
    "\n"
    "  nexora-login list                    les réglages de ce PC\n"
    "  nexora-login get REGLAGE             une valeur\n"
    "  sudo nexora-login set REGLAGE VALEUR change une valeur\n"
    "  sudo nexora-login picture <IMAGE     change l'image de fond\n"
    "  sudo nexora-login reset REGLAGE|all  remet la valeur d'origine\n";

bool is_color(const std::string &value)
{
    return value.size() == 7 && value[0] == '#' && std::all_of(value.begin() + 1, value.end(), [](unsigned char c) { return std::isxdigit(c); });
}

bool lightdm()
{
    return access("/usr/bin/lightdm-gtk-greeter", X_OK) == 0;
}

struct Key {
    std::string name;
    // What the person sees, and what the file of the login screen holds.
    std::map<std::string, std::string> words;
    // Without a list of words: a size, written between these two.
    std::string before;
};

const std::map<std::string, Key> &keys()
{
    static const std::map<std::string, Key> gtk = {
        {"theme", {"theme-name", {{"dark", "Orchis-Dark"}, {"light", "Orchis-Light"}}, ""}},
        {"format", {"clock-format", {{"time", "%H:%M"}, {"seconds", "%H:%M:%S"}, {"date", "%A %d %B, %H:%M"}}, ""}},
        {"place", {"position", {{"left", "25%,center 50%,center"}, {"center", "50%,center 50%,center"}, {"right", "75%,center 50%,center"}}, ""}},
        {"bar", {"panel-position", {{"top", "top"}, {"bottom", "bottom"}}, ""}},
        {"photo", {"hide-user-image", {{"true", "false"}, {"false", "true"}}, ""}},
        {"size", {"font-name", {}, "Inter "}}};
    static const std::map<std::string, Key> breeze = {
        {"clock", {"showClock", {{"true", "true"}, {"false", "false"}}, ""}},
        {"size", {"fontSize", {}, ""}}};
    return lightdm() ? gtk : breeze;
}

const char *group() { return lightdm() ? "greeter" : "General"; }
const char *ours() { return lightdm() ? lightdm_file : sddm_file; }

std::string read_key(const char *file, const std::string &name)
{
    GKeyFile *keys = g_key_file_new();
    std::string result;
    if (g_key_file_load_from_file(keys, file, G_KEY_FILE_NONE, nullptr))
        if (char *value = g_key_file_get_string(keys, group(), name.c_str(), nullptr)) {
            result = value;
            g_free(value);
        }
    g_key_file_unref(keys);
    return result;
}

// The same order as the login screen: the first file that has the key wins.
std::string now(const std::string &name)
{
    if (!lightdm()) return read_key(sddm_file, name);
    for (const char *file : {lightdm_own, lightdm_file, lightdm_shipped})
        if (const std::string value = read_key(file, name); !value.empty()) return value;
    return "";
}

void change(const std::map<std::string, std::string> &values)
{
    if (lightdm())
        for (const auto &[name, value] : values)
            if (!read_key(lightdm_own, name).empty()) throw Error("Ce réglage est déjà choisi à la main dans " + std::string(lightdm_own) + " : enlève-le de ce fichier d'abord.");
    const fs::path file = ours();
    GKeyFile *keys = g_key_file_new();
    g_key_file_load_from_file(keys, file.c_str(), G_KEY_FILE_KEEP_COMMENTS, nullptr);
    for (const auto &[name, value] : values) {
        if (value.empty()) g_key_file_remove_key(keys, group(), name.c_str(), nullptr);
        else g_key_file_set_string(keys, group(), name.c_str(), value.c_str());
    }
    gsize size = 0;
    char *text = g_key_file_to_data(keys, &size, nullptr);
    g_key_file_unref(keys);
    std::error_code problem;
    fs::create_directories(file.parent_path(), problem);
    const bool good = g_file_set_contents_full(file.c_str(), text, static_cast<gssize>(size), static_cast<GFileSetContentsFlags>(G_FILE_SET_CONTENTS_CONSISTENT | G_FILE_SET_CONTENTS_DURABLE), 0644, nullptr);
    g_free(text);
    // The login screen runs as somebody else, who has to read it.
    if (!good || chmod(file.c_str(), 0644) != 0) throw Error("Impossible d'écrire dans " + file.string());
}

void background(const std::string &value)
{
    if (lightdm()) return change({{"background", value}});
    if (is_color(value)) change({{"type", "color"}, {"color", value}});
    else change({{"type", "image"}, {"background", value}});
}

std::string get(const std::string &id)
{
    if (id == "color" || id == "wallpaper") {
        const std::string value = lightdm() ? now("background") : now(now("type") == "color" ? "color" : "background");
        return is_color(value) == (id == "color") ? value : "";
    }
    const auto found = keys().find(id);
    if (found == keys().end()) throw Error("Réglage inconnu sur cet écran de connexion : " + id, 2);
    const std::string value = now(found->second.name);
    for (const auto &[word, held] : found->second.words)
        if (held == value) return word;
    if (found->second.words.empty()) {
        const auto digit = value.find_last_not_of("0123456789");
        return digit == std::string::npos ? value : value.substr(digit + 1);
    }
    return "";
}

void set(const std::string &id, const std::string &value)
{
    if (id == "color") {
        if (!is_color(value)) throw Error("Il faut une couleur comme #35a854.", 2);
        return background(value);
    }
    const auto found = keys().find(id);
    if (found == keys().end()) throw Error("Réglage inconnu sur cet écran de connexion : " + id, 2);
    const Key &key = found->second;
    std::map<std::string, std::string> values;
    if (key.words.empty()) {
        static const std::vector<std::string> sizes = {"8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18", "19", "20"};
        if (std::find(sizes.begin(), sizes.end(), value) == sizes.end()) throw Error("Il faut une taille de 8 à 20.", 2);
        values[key.name] = key.before + value;
    } else {
        const auto word = key.words.find(value);
        if (word == key.words.end()) throw Error("Choix inconnu : " + value, 2);
        values[key.name] = word->second;
        if (id == "theme") values["icon-theme-name"] = value == "dark" ? "NEXORA-Dark" : "NEXORA-Light";
    }
    change(values);
}

void picture()
{
    std::string bytes;
    char block[65536];
    for (;;) {
        const ssize_t count = read(STDIN_FILENO, block, sizeof block);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) throw Error("L'image n'a pas pu être lue.");
        if (count == 0) break;
        bytes.append(block, static_cast<std::size_t>(count));
        if (bytes.size() > largest) throw Error("Cette image est trop lourde : 25 Mo au maximum.", 2);
    }
    const bool jpeg = bytes.compare(0, 3, "\xff\xd8\xff") == 0, png = bytes.compare(0, 8, "\x89PNG\r\n\x1a\n") == 0;
    if (bytes.size() < 100 || (!jpeg && !png)) throw Error("Il faut une image JPEG ou PNG.", 2);
    fs::create_directories(pictures);
    if (chmod(pictures, 0755) != 0) throw Error("Impossible de préparer " + std::string(pictures));
    const std::string old = get("wallpaper");
    // A new name each time, so that the last picture is still there to undo.
    const std::string file = std::string(pictures) + "/background-" + std::to_string(g_get_real_time()) + (jpeg ? ".jpg" : ".png");
    if (!g_file_set_contents(file.c_str(), bytes.data(), static_cast<gssize>(bytes.size()), nullptr) || chmod(file.c_str(), 0644) != 0) throw Error("Impossible d'enregistrer l'image.");
    background(file);
    std::error_code problem;
    for (const auto &item : fs::directory_iterator(pictures, problem)) {
        const std::string name = item.path().filename().string();
        if (name.rfind("background-", 0) == 0 && item.path() != file && item.path() != old) fs::remove(item.path(), problem);
    }
}

void reset(const std::string &id)
{
    const bool all = id == "all";
    if (!all && id != "color" && id != "wallpaper" && !keys().count(id)) throw Error("Réglage inconnu sur cet écran de connexion : " + id, 2);
    if (all || id == "color" || id == "wallpaper") {
        if (lightdm()) change({{"background", ""}});
        else background(shipped_picture);
    }
    for (const auto &[name, key] : keys()) {
        if (!all && name != id) continue;
        // Breeze has its own values for what is not in the file.
        if (name == "theme") change({{key.name, ""}, {"icon-theme-name", ""}});
        else if (lightdm()) change({{key.name, ""}});
        else change({{key.name, name == "size" ? "10" : "true"}});
    }
}

int run_command(const std::vector<std::string> &arguments)
{
    const std::size_t count = arguments.size();
    if (count == 0 || arguments[0] == "--help") {
        std::cout << help;
        return 0;
    }
    if (!lightdm() && access(sddm_file, R_OK) != 0) throw Error("Cet écran de connexion n'est pas celui de NEXORA.", 3);
    const std::string &command = arguments[0];
    if (command == "get" && count == 2) return std::cout << get(arguments[1]) << '\n', 0;
    if (command == "list" && count == 1) {
        std::cout << "wallpaper\t" << get("wallpaper") << "\ncolor\t" << get("color") << '\n';
        for (const auto &[name, key] : keys()) std::cout << name << '\t' << get(name) << '\n';
        return 0;
    }
    const bool known = (command == "set" && count == 3) || (command == "picture" && count == 1) || (command == "reset" && count == 2);
    if (!known) throw Error(help, 2);
    if (geteuid() != 0) throw Error("Il faut les droits administrateur : relance avec sudo.", 4);
    umask(022);
    if (command == "set") set(arguments[1], arguments[2]);
    else if (command == "picture") picture();
    else reset(arguments[1]);
    return 0;
}

}

int main(int argc, char **argv)
{
    try {
        return run_command({argv + 1, argv + argc});
    } catch (const Error &error) {
        std::cerr << error.what() << '\n';
        return error.code();
    } catch (const std::exception &error) {
        std::cerr << "Erreur inattendue : " << error.what() << '\n';
        return 1;
    }
}
