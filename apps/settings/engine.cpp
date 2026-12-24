#include "settings/engine.hpp"

#include "common/process.hpp"
#include "common/text.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <gio/gdesktopappinfo.h>
#include <iterator>
#include <set>
#include <unistd.h>

namespace nexora::settings {

namespace fs = std::filesystem;

namespace {

bool starts(const std::string &text, const std::string &with) { return text.rfind(with, 0) == 0; }

std::string read(const fs::path &path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

// All or nothing: a power cut must not leave half a file.
void write(const fs::path &path, const std::string &text)
{
    std::error_code problem;
    fs::create_directories(path.parent_path(), problem);
    const fs::path next = path.string() + ".new";
    std::ofstream file(next, std::ios::binary);
    file << text;
    file.close();
    if (!file.fail()) fs::rename(next, path, problem);
    if (file.fail() || problem) throw Error("Impossible d'écrire dans " + path.string());
}

fs::path config() { return g_get_user_config_dir(); }
fs::path originals() { return config() / "nexora" / "settings-original"; }

std::string decimal(double value)
{
    char text[G_ASCII_DTOSTR_BUF_SIZE];
    return g_ascii_formatd(text, sizeof text, "%.4g", value);
}

bool decimal(const std::string &text, double &value)
{
    if (text.empty()) return false;
    char *end = nullptr;
    value = g_ascii_strtod(text.c_str(), &end);
    return !*end && std::isfinite(value);
}

bool color(const std::string &text)
{
    return text.size() == 7 && text[0] == '#' && std::all_of(text.begin() + 1, text.end(), [](unsigned char c) { return g_ascii_isxdigit(c); });
}

std::array<int, 3> parts(const std::string &text)
{
    const long all = std::strtol(text.c_str() + 1, nullptr, 16);
    return {static_cast<int>(all >> 16 & 255), static_cast<int>(all >> 8 & 255), static_cast<int>(all & 255)};
}

std::string hex(int red, int green, int blue)
{
    char text[8];
    g_snprintf(text, sizeof text, "#%02x%02x%02x", red & 255, green & 255, blue & 255);
    return text;
}

std::string lighter(const std::string &from)
{
    const auto [red, green, blue] = parts(from);
    return hex(red + (255 - red) / 4, green + (255 - green) / 4, blue + (255 - blue) / 4);
}

void replace_all(std::string &text, const std::string &from, const std::string &to)
{
    if (from.empty() || from == to) return;
    for (std::size_t at = 0; (at = text.find(from, at)) != std::string::npos; at += to.size()) text.replace(at, from.size(), to);
}

std::string print(GVariant *value)
{
    if (!value) return "";
    switch (g_variant_classify(value)) {
    case G_VARIANT_CLASS_BOOLEAN: return g_variant_get_boolean(value) ? "true" : "false";
    case G_VARIANT_CLASS_STRING: return g_variant_get_string(value, nullptr);
    case G_VARIANT_CLASS_INT32: return std::to_string(g_variant_get_int32(value));
    case G_VARIANT_CLASS_UINT32: return std::to_string(g_variant_get_uint32(value));
    case G_VARIANT_CLASS_DOUBLE: return decimal(g_variant_get_double(value));
    default: return "";
    }
}

bool installed(const std::string &program)
{
    char *found = g_find_program_in_path(program.c_str());
    g_free(found);
    return found != nullptr;
}

void must(const std::vector<std::string> &command)
{
    const auto result = run(command);
    if (!result.ok()) throw Error(trim(result.err).empty() ? "La commande " + command[0] + " a échoué." : trim(result.err));
}

// Runs the part that changes the login screen, after the password.
void administrator(std::vector<std::string> command, const std::string &input = "")
{
    command.insert(command.begin(), {"pkexec", "/usr/bin/nexora-login"});
    const auto result = run(command, input);
    if (result.code == 126) throw Error("Mot de passe non donné : rien n'a changé.");
    if (!result.ok()) throw Error(trim(result.err).empty() ? "L'écran de connexion n'a pas pu être changé." : trim(result.err));
}

std::vector<fs::path> folders(const char *kind)
{
    std::vector<fs::path> result = {fs::path(g_get_user_data_dir()) / kind, fs::path(g_get_home_dir()) / ("." + std::string(kind))};
    for (const char *const *base = g_get_system_data_dirs(); *base; base++) result.push_back(fs::path(*base) / kind);
    return result;
}

// Themes, icons and cursors: a folder is one when it has this file or folder in it.
std::vector<Option> scan(const char *kind, const std::vector<std::string> &inside)
{
    std::set<std::string> names;
    for (const auto &folder : folders(kind)) {
        std::error_code problem;
        for (const auto &item : fs::directory_iterator(folder, problem)) {
            const std::string name = item.path().filename().string();
            for (const auto &file : inside)
                if (fs::exists(item.path() / file, problem) && plain(name)) names.insert(name);
        }
    }
    std::vector<Option> result;
    for (const auto &name : names) result.push_back({name, name});
    return result;
}

std::vector<Option> icon_themes()
{
    auto result = scan("icons", {"index.theme"});
    // A theme that only has mouse pointers would leave the desktop without icons.
    result.erase(std::remove_if(result.begin(), result.end(), [](const Option &option) {
        if (option.value == "hicolor" || option.value == "default") return true;
        for (const auto &folder : folders("icons")) {
            const auto text = read(folder / option.value / "index.theme");
            if (!text.empty()) return text.find("\nDirectories=") == std::string::npos && text.find("\nInherits=") == std::string::npos;
        }
        return true;
    }), result.end());
    return result;
}

std::vector<Option> files(const char *kind, const std::string &extension)
{
    std::set<std::string> names;
    for (const auto &folder : folders(kind)) {
        std::error_code problem;
        for (const auto &item : fs::directory_iterator(folder, problem))
            if (item.path().extension() == extension && plain(item.path().stem().string())) names.insert(item.path().stem().string());
    }
    std::vector<Option> result;
    for (const auto &name : names) result.push_back({name, name});
    return result;
}

std::vector<Option> programs(const std::string &types)
{
    std::vector<Option> result;
    GList *found = g_app_info_get_all_for_type(split(types, ',').front().c_str());
    for (GList *item = found; item; item = item->next)
        if (g_app_info_get_id(G_APP_INFO(item->data))) result.push_back({g_app_info_get_id(G_APP_INFO(item->data)), g_app_info_get_name(G_APP_INFO(item->data))});
    g_list_free_full(found, g_object_unref);
    return result;
}

const fs::path layouts = "/usr/share/nexora/layouts";

std::vector<Option> layout_list()
{
    std::vector<Option> result = {{"default", "NEXORA : menu et icônes à gauche"}};
    std::error_code problem;
    for (const auto &[name, label] : std::vector<std::pair<const char *, const char *>> {
             {"classic", "Classique : fenêtres avec leur nom"}, {"centered", "Centrée : menu et icônes au milieu"}, {"dock", "Barre en haut et dock en bas"}})
        if (fs::exists(layouts / (std::string(name) + ".xml"), problem)) result.push_back({name, label});
    if (fs::exists(config() / "nexora" / "xfce4-panel.backup.xml", problem)) result.push_back({"previous", "Ma disposition précédente"});
    return result;
}

bool any_in(const char *folder, const char *inside = "")
{
    std::error_code problem;
    for (const auto &item : fs::directory_iterator(folder, problem))
        if (fs::exists(item.path() / inside, problem)) return true;
    return false;
}

}

bool plain(const std::string &text)
{
    return !text.empty() && text.size() < 4096 && text.front() != '-' && g_utf8_validate(text.c_str(), static_cast<gssize>(text.size()), nullptr)
        && std::none_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == 127; });
}

Desktop current_desktop()
{
    const char *name = g_getenv("XDG_CURRENT_DESKTOP");
    const std::string text = lower(name ? name : "");
    if (text.find("xfce") != std::string::npos) return Desktop::xfce;
    if (text.find("kde") != std::string::npos) return Desktop::plasma;
    return Desktop::other;
}

// Qt writes "Inter,10,-1,5,600,0,..." where GTK writes "Inter Semi-Bold 10".
std::string font_from_kde(const std::string &text)
{
    const auto fields = split(text, ',');
    if (fields.size() < 2) return "";
    long weight = 400;
    if (fields.size() > 4) number(fields[4], 1, 1000, weight);
    return fields[0] + (weight >= 700 ? " Bold" : weight >= 600 ? " Semi-Bold" : "") + " " + fields[1];
}

std::string font_to_kde(const std::string &text)
{
    const auto space = text.rfind(' ');
    std::string family = text.substr(0, space);
    int weight = 400;
    for (const auto &[word, value] : std::vector<std::pair<std::string, int>> {{" Semi-Bold", 600}, {" Bold", 700}, {" Medium", 500}, {" Regular", 400}})
        if (family.size() > word.size() && family.compare(family.size() - word.size(), word.size(), word) == 0) {
            family.resize(family.size() - word.size());
            weight = value;
            break;
        }
    return family + "," + text.substr(space + 1) + ",-1,5," + std::to_string(weight) + ",0,0,0,0,0,0,0,0,0,0,1";
}

// GKeyFile refuses the files of KDE, which have groups inside groups.
std::string ini_value(const std::string &text, const std::string &group, const std::string &key, bool &found)
{
    bool inside = false;
    std::string result;
    found = false;
    for (const auto &raw : lines(text)) {
        const std::string line = trim(raw);
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') {
            inside = line == "[" + group + "]";
            continue;
        }
        const auto equal = line.find('=');
        if (!inside || equal == std::string::npos || trim(line.substr(0, equal)) != key) continue;
        result = trim(line.substr(equal + 1));
        found = true;
    }
    return result;
}

// The person may have changed this file too: only our color is replaced in it.
std::string change_accent(const std::string &css, const std::string &to)
{
    const std::string mark = "@define-color accent_bg_color ";
    const auto at = css.find(mark);
    const std::string from = at == std::string::npos ? "" : lower(css.substr(at + mark.size(), 7));
    if (!color(from))
        return css + "\n/* Accent colour chosen in the NEXORA settings. */\n@define-color theme_selected_bg_color " + to + ";\n@define-color accent_color " + lighter(to)
            + ";\n" + mark + to + ";\nentry selection, textview text selection, label selection { background-color: " + to + "; }\nswitch:checked, progressbar progress, scale highlight { background-color: " + to + "; }\n";
    std::string result = css;
    const auto shades = [](const std::string &value) { const auto [red, green, blue] = parts(value); return "rgba(" + std::to_string(red) + ", " + std::to_string(green) + ", " + std::to_string(blue) + ","; };
    const auto light = result.find("@define-color accent_color ");
    if (light != std::string::npos && color(result.substr(light + 27, 7))) replace_all(result, result.substr(light + 27, 7), lighter(to));
    replace_all(result, css.substr(at + mark.size(), 7), to);
    replace_all(result, from, to);
    replace_all(result, shades(from), shades(to));
    return result;
}

Engine::Engine(Desktop desktop) : desktop_(desktop) { bus_ = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr); }

void Engine::forget_cache()
{
    for (auto &[name, values] : channels_)
        for (auto &[key, value] : values) g_variant_unref(value);
    channels_.clear();
    files_.clear();
}

Engine::~Engine()
{
    forget_cache();
    if (bus_) g_object_unref(bus_);
}

const Source &Engine::source(const Setting &setting) const
{
    static const Source nothing;
    return desktop_ == Desktop::xfce ? setting.xfce : desktop_ == Desktop::plasma ? setting.plasma : nothing;
}

// --- XFCE

std::map<std::string, GVariant *> &Engine::channel(const std::string &name)
{
    const auto known = channels_.find(name);
    if (known != channels_.end()) return known->second;
    auto &values = channels_[name];
    if (!bus_) return values;
    GVariant *answer = g_dbus_connection_call_sync(bus_, "org.xfce.Xfconf", "/org/xfce/Xfconf", "org.xfce.Xfconf", "GetAllProperties",
        g_variant_new("(ss)", name.c_str(), "/"), G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, nullptr);
    if (!answer) return values;
    GVariantIter *list = nullptr;
    const char *key = nullptr;
    GVariant *value = nullptr;
    g_variant_get(answer, "(a{sv})", &list);
    while (g_variant_iter_next(list, "{&sv}", &key, &value)) values[key] = value;
    g_variant_iter_free(list);
    g_variant_unref(answer);
    return values;
}

// The number of a panel or of a plugin changes from one layout to the next:
//   @panel1/size        the first panel in the list
//   @clock/digital-...  the first plugin of that kind
// Gives nothing when this layout does not have it.
std::string Engine::path(const std::string &name, const std::string &property)
{
    if (property.empty() || property[0] != '@') return property;
    const std::string what = property.substr(1, property.find('/') - 1), rest = property.substr(property.find('/'));
    auto &values = channel(name);
    if (what == "panel1" || what == "panel2") {
        const auto list = values.find("/panels");
        if (list == values.end() || !g_variant_is_container(list->second)) return "";
        const gsize wanted = what == "panel1" ? 0 : 1;
        if (g_variant_n_children(list->second) <= wanted) return "";
        GVariant *child = g_variant_get_child_value(list->second, wanted);
        GVariant *inner = g_variant_is_of_type(child, G_VARIANT_TYPE_VARIANT) ? g_variant_get_variant(child) : g_variant_ref(child);
        const std::string number = print(inner);
        g_variant_unref(inner);
        g_variant_unref(child);
        return number.empty() ? "" : "/panels/panel-" + number + rest;
    }
    for (const auto &[key, value] : values)
        if (starts(key, "/plugins/plugin-") && key.find('/', 16) == std::string::npos && print(value) == what) return key + rest;
    return "";
}

GVariant *Engine::xfconf(const std::string &name, const std::string &property)
{
    const std::string key = path(name, property);
    auto &values = channel(name);
    const auto found = values.find(key);
    return key.empty() || found == values.end() ? nullptr : found->second;
}

std::string Engine::xfconf_text(const std::string &name, const std::string &property) { return print(xfconf(name, property)); }

void Engine::xfconf_write(const std::string &name, const std::string &property, GVariant *value)
{
    g_variant_ref_sink(value);
    const std::string key = path(name, property);
    if (key.empty() || !bus_) {
        g_variant_unref(value);
        throw Error("Ce réglage n'existe pas avec la barre actuelle.");
    }
    GError *error = nullptr;
    GVariant *answer = g_dbus_connection_call_sync(bus_, "org.xfce.Xfconf", "/org/xfce/Xfconf", "org.xfce.Xfconf", "SetProperty",
        g_variant_new("(ssv)", name.c_str(), key.c_str(), value), nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &error);
    if (!answer) {
        const std::string why = error->message;
        g_error_free(error);
        g_variant_unref(value);
        throw Error("XFCE a refusé ce réglage : " + why);
    }
    g_variant_unref(answer);
    GVariant *&kept = channel(name)[key];
    if (kept) g_variant_unref(kept);
    kept = value;
}

void Engine::xfconf_set(const std::string &name, const std::string &property, const std::string &type, const std::string &value)
{
    double amount = 0;
    decimal(value, amount);
    std::string kind = type;
    // XFCE ignores a value of another type than the one it expects.
    if (GVariant *now = xfconf(name, property); now && kind != "percent") {
        if (g_variant_is_of_type(now, G_VARIANT_TYPE_INT32)) kind = "int";
        if (g_variant_is_of_type(now, G_VARIANT_TYPE_UINT32)) kind = "uint";
    }
    xfconf_write(name, property, kind == "bool" ? g_variant_new_boolean(value == "true")
        : kind == "int" ? g_variant_new_int32(static_cast<gint32>(std::lround(amount)))
        : kind == "uint" ? g_variant_new_uint32(static_cast<guint32>(std::lround(amount)))
        : kind == "double" ? g_variant_new_double(amount)
        : kind == "percent" ? g_variant_new_double(amount / 100)
        : g_variant_new_string(value.c_str()));
}

// --- Plasma

std::string Engine::kconf(const std::string &file, const std::string &group, const std::string &key, bool &found)
{
    // Plasma keeps the values of the current look in kdedefaults, and drops from
    // the first file whatever is the same.
    for (const fs::path &folder : {config(), config() / "kdedefaults", fs::path("/etc/xdg")}) {
        const std::string place = (folder / file).string();
        if (!files_.count(place)) files_[place] = read(place);
        const std::string value = ini_value(files_[place], group, key, found);
        if (found) return value;
    }
    return "";
}

void Engine::kconf_set(const std::string &file, const std::string &group, const std::string &key, const std::string &value)
{
    must({"kwriteconfig6", "--notify", "--file", file, "--group", group, "--key", key, value});
    files_.clear();
    // The window manager reads its file again only when it is asked to.
    if (bus_ && (file == "kwinrc" || group == "KDE"))
        if (GVariant *answer = g_dbus_connection_call_sync(bus_, "org.kde.KWin", "/KWin", "org.kde.KWin", "reconfigure", nullptr, nullptr, G_DBUS_CALL_FLAGS_NO_AUTO_START, 5000, nullptr, nullptr)) g_variant_unref(answer);
    if (bus_ && file == "kscreenlockerrc")
        if (GVariant *answer = g_dbus_connection_call_sync(bus_, "org.freedesktop.ScreenSaver", "/ScreenSaver", "org.kde.screensaver", "configure", nullptr, nullptr, G_DBUS_CALL_FLAGS_NO_AUTO_START, 5000, nullptr, nullptr)) g_variant_unref(answer);
}

std::string Engine::plasma_script(const std::string &script)
{
    GError *error = nullptr;
    GVariant *answer = bus_ ? g_dbus_connection_call_sync(bus_, "org.kde.plasmashell", "/PlasmaShell", "org.kde.PlasmaShell", "evaluateScript",
        g_variant_new("(s)", script.c_str()), G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NO_AUTO_START, 8000, nullptr, &error) : nullptr;
    if (!answer) {
        const std::string why = error ? error->message : "pas de session";
        if (error) g_error_free(error);
        throw Error("Plasma ne répond pas : " + why);
    }
    const char *text = nullptr;
    g_variant_get(answer, "(&s)", &text);
    const std::string result = trim(text);
    g_variant_unref(answer);
    return result;
}

// The battery is an applet of the tray, which keeps it in its own settings.
// "then" is run at that place. The list of applets has to be copied: Plasma reads
// it again each time it is used, and it is another list once we moved.
std::string Engine::battery_script(const std::string &then)
{
    return plasma_script("panels().forEach(function(bar) { bar.widgets('org.kde.plasma.systemtray').forEach(function(tray) {"
                         "tray.currentConfigGroup = ['Applets'];"
                         "tray.configGroups.join(',').split(',').forEach(function(id) { tray.currentConfigGroup = ['Applets', id];"
                         "if (String(tray.readConfig('plugin')) !== 'org.kde.plasma.battery') return;"
                         "tray.currentConfigGroup = ['Applets', id, 'Configuration', 'General']; " + then + " }); }); });");
}

// --- What exists here

bool Engine::ready(const Setting &setting)
{
    const Source &from = source(setting);
    switch (from.how) {
    case Source::How::none: return false;
    case Source::How::xfconf: return !path(from.a, from.b).empty();
    case Source::How::kconf: return installed("kwriteconfig6");
    case Source::How::panel:
        try { return plasma_script("print(panels().length > " + from.a + ")") == "true"; } catch (const Error &) { return false; }
    case Source::How::special: break;
    }
    if (from.a == "panel-place" || from.a == "panel-color" || from.a == "panel-alpha") return !path("xfce4-panel", "@panel" + from.b + "/size").empty();
    if (from.a == "power") return installed("powerprofilesctl");
    if (from.a == "volume" || from.a == "sound") return installed("wpctl") && run({"wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"}).ok();
    if (from.a == "wifi") return installed("nmcli") && any_in("/sys/class/net", "wireless");
    if (from.a == "bluetooth") return installed("bluetoothctl") && any_in("/sys/class/bluetooth");
    if (from.a == "layout") return installed("nexora-customize");
    if (from.a == "night") return installed("nexora-night");
    if (from.a == "battery-percent") {
        try { return battery_script("print('here');").rfind("here", 0) == 0; } catch (const Error &) { return false; }
    }
    if (from.a == "command") return installed(from.b);
    if (from.a == "login") return installed("nexora-login") && installed("pkexec") && run({"nexora-login", "get", from.b}).ok();
    if (from.a == "program") return options(setting).size() > 1;
    return true;
}

std::vector<Setting> Engine::available()
{
    list_.clear();
    for (const auto &setting : catalog())
        if (ready(setting)) list_.push_back(setting);
    for (auto &setting : startup_programs()) list_.push_back(std::move(setting));
    return list_;
}

const Setting &Engine::find(const std::string &id)
{
    if (list_.empty()) {
        // One setting: no need to look whether all the others exist.
        for (const auto &setting : catalog())
            if (setting.id == id && ready(setting)) return setting;
        available();
    }
    const auto found = std::find_if(list_.begin(), list_.end(), [&](const Setting &setting) { return setting.id == id; });
    if (found == list_.end()) throw Error("Réglage inconnu sur ce bureau : " + id, 2);
    return *found;
}

std::vector<Option> Engine::options(const Setting &setting) const
{
    if (setting.list == "themes") return scan("themes", {"gtk-3.0/gtk.css"});
    if (setting.list == "borders") return scan("themes", {"xfwm4/themerc"});
    if (setting.list == "icons") return icon_themes();
    if (setting.list == "cursors") return scan("icons", {"cursors"});
    if (setting.list == "notifications") return scan("themes", {"xfce-notify-4.0/gtk.css"});
    if (setting.list == "schemes") return files("color-schemes", ".colors");
    if (setting.list == "styles") return scan("plasma/desktoptheme", {"metadata.json", "metadata.desktop"});
    if (setting.list == "layouts") return layout_list();
    if (setting.list == "zones") {
        std::vector<Option> result;
        for (const auto &zone : lines(run({"timedatectl", "list-timezones"}).out)) result.push_back({zone, zone});
        return result;
    }
    if (starts(setting.list, "open:")) return programs(setting.list.substr(5));
    return setting.options;
}

// The programs that start with the session, from the system and from the person.
std::vector<Setting> Engine::startup_programs() const
{
    std::map<std::string, fs::path> found;
    std::error_code problem;
    for (const auto &folder : {fs::path("/etc/xdg/autostart"), config() / "autostart"})
        for (const auto &item : fs::directory_iterator(folder, problem))
            if (item.path().extension() == ".desktop" && plain(item.path().filename().string())) found[item.path().filename().string()] = item.path();
    std::vector<Setting> result;
    const char *here = desktop_ == Desktop::xfce ? "XFCE" : desktop_ == Desktop::plasma ? "KDE" : "";
    for (const auto &[name, file] : found) {
        GKeyFile *keys = g_key_file_new();
        if (g_key_file_load_from_file(keys, file.c_str(), G_KEY_FILE_NONE, nullptr)) {
            const auto text = [&](const char *key) { char *value = g_key_file_get_locale_string(keys, "Desktop Entry", key, nullptr, nullptr); std::string copy = value ? value : ""; g_free(value); return copy; };
            const auto only = split(text("OnlyShowIn"), ';'), never = split(text("NotShowIn"), ';');
            // Parts of the desktop itself: without them it does not work.
            const bool part = text("NoDisplay") == "true" || starts(name, "xf") || name.find("polkit") != std::string::npos || starts(name, "at-spi") || starts(name, "org.kde.plasma") || starts(name, "nexora-wallpaper") || starts(name, "nexora-display") || starts(name, "nexora-plasma");
            if (!part && (only.empty() || std::count(only.begin(), only.end(), here)) && !std::count(never.begin(), never.end(), here)) {
                Setting setting;
                setting.id = "start." + name.substr(0, name.size() - 8);
                setting.page = "apps";
                setting.section = "Lancés avec la session";
                setting.title = text("Name").empty() ? name : text("Name");
                setting.help = text("Comment");
                setting.standard = "true";
                setting.words = "démarrage autostart";
                setting.personal = false;
                setting.xfce = setting.plasma = {Source::How::special, "startup", name, ""};
                result.push_back(setting);
            }
        }
        g_key_file_unref(keys);
    }
    return result;
}

// --- Reading

std::string Engine::get(const Setting &setting)
{
    if (setting.gesture) return "";
    const Source &from = source(setting);
    std::string value;
    if (from.how == Source::How::xfconf) {
        value = xfconf_text(from.a, from.b);
        if (double amount = 0; from.c == "percent" && decimal(value, amount)) value = std::to_string(std::lround(amount * 100));
    } else if (from.how == Source::How::kconf) {
        bool found = false;
        // "First|Second": two keys that only make sense together.
        const auto keys = split(from.c, '|');
        for (std::size_t i = 0; i < keys.size(); i++) {
            bool here = false;
            value += (i ? "|" : "") + kconf(from.a, from.b, keys[i], here);
            found = found || here;
        }
        if (!found) value.clear();
        else if (setting.kind == Kind::toggle) value = lower(value) == "true" || value == "1" || lower(value) == "on" || lower(value) == "yes" ? "true" : "false";
        else if (setting.kind == Kind::font) value = font_from_kde(value);
    } else if (from.how == Source::How::panel) value = plasma_script("print(panels()[" + from.a + "]." + from.b + ")");
    else if (from.how == Source::How::special) value = special_get(setting, from);
    return value.empty() ? setting.standard : value;
}

std::string Engine::special_get(const Setting &setting, const Source &from)
{
    const bool xfce = desktop_ == Desktop::xfce;
    bool found = false;
    const std::string &what = from.a;
    if (what == "dark") return lower(xfce ? xfconf_text("xsettings", "/Net/ThemeName") : kconf("kdeglobals", "General", "ColorScheme", found)).find("dark") != std::string::npos ? "true" : "false";
    if (what == "accent") {
        if (xfce) {
            const std::string css = read(config() / "gtk-3.0" / "gtk.css"), mark = "@define-color accent_bg_color ";
            const auto at = css.find(mark);
            const std::string value = at == std::string::npos ? "" : lower(css.substr(at + mark.size(), 7));
            return color(value) ? value : "";
        }
        const auto numbers = split(kconf("kdeglobals", "General", "AccentColor", found), ',');
        long rgb[3] = {0, 0, 0};
        if (numbers.size() < 3 || !number(numbers[0], 0, 255, rgb[0]) || !number(numbers[1], 0, 255, rgb[1]) || !number(numbers[2], 0, 255, rgb[2])) return "";
        return hex(static_cast<int>(rgb[0]), static_cast<int>(rgb[1]), static_cast<int>(rgb[2]));
    }
    if (what == "wallpaper" || what == "wallpaper-style") {
        if (!xfce) {
            if (what == "wallpaper-style") return "";
            std::string image = plasma_script("var d = desktops()[0]; d.currentConfigGroup = ['Wallpaper', 'org.kde.image', 'General']; print(d.readConfig('Image'))");
            return starts(image, "file://") ? image.substr(7) : image;
        }
        const std::string end = what == "wallpaper" ? "/last-image" : "/image-style";
        for (const auto &[key, value] : channel("xfce4-desktop"))
            if (starts(key, "/backdrop/") && key.size() > end.size() && key.compare(key.size() - end.size(), end.size(), end) == 0) return print(value);
        return "";
    }
    if (what == "night") return xfconf_text("nexora-night", "/on");
    if (what == "battery-percent") return battery_script("print(String(tray.readConfig('showPercentage', false)));").rfind("true", 0) == 0 ? "true" : "false";
    if (what == "panel-place") {
        // "p=12;x=0;y=0": 1 to 4 right, 5 to 8 left, then top and bottom in turn.
        const std::string text = xfconf_text("xfce4-panel", "@panel" + from.b + "/position");
        long place = 0;
        if (starts(text, "p=")) number(text.substr(2, text.find(';') - 2), 0, 12, place);
        const std::string mode = xfconf_text("xfce4-panel", "@panel" + from.b + "/mode");
        if (mode == "1" || mode == "2") return place >= 1 && place <= 4 ? "right" : "left";
        return place == 2 || place == 6 || place == 9 || place == 11 ? "top" : "bottom";
    }
    if (what == "panel-color" || what == "panel-alpha") {
        GVariant *list = xfconf("xfce4-panel", "@panel" + from.b + "/background-rgba");
        if (!list || !g_variant_is_container(list) || g_variant_n_children(list) != 4) return "";
        double all[4] = {0, 0, 0, 1};
        for (gsize i = 0; i < 4; i++) {
            GVariant *child = g_variant_get_child_value(list, i), *inner = g_variant_is_of_type(child, G_VARIANT_TYPE_VARIANT) ? g_variant_get_variant(child) : g_variant_ref(child);
            if (g_variant_is_of_type(inner, G_VARIANT_TYPE_DOUBLE)) all[i] = std::clamp(g_variant_get_double(inner), 0.0, 1.0);
            g_variant_unref(inner);
            g_variant_unref(child);
        }
        const auto byte = [](double value) { return static_cast<int>(std::lround(value * 255)); };
        return what == "panel-alpha" ? std::to_string(std::lround(all[3] * 100)) : hex(byte(all[0]), byte(all[1]), byte(all[2]));
    }
    if (what == "cursor") return kconf("kcminputrc", "Mouse", "cursorTheme", found);
    if (what == "scheme") return kconf("kdeglobals", "General", "ColorScheme", found);
    if (what == "icons") return kconf("kdeglobals", "Icons", "Theme", found);
    if (what == "plasma-style") return kconf("plasmarc", "Theme", "name", found);
    if (what == "login") return trim(run({"nexora-login", "get", from.b}).out);
    if (what == "power") return trim(run({"powerprofilesctl", "get"}).out);
    if (what == "volume" || what == "sound") {
        const auto answer = words(run({"wpctl", "get-volume", "@DEFAULT_AUDIO_SINK@"}).out);
        double amount = 0;
        if (what == "sound") return answer.size() > 2 ? "false" : "true";
        return answer.size() > 1 && decimal(answer[1], amount) ? std::to_string(std::lround(amount * 100)) : "";
    }
    if (what == "wifi") return trim(run({"nmcli", "radio", "wifi"}).out) == "enabled" ? "true" : "false";
    if (what == "bluetooth") return run({"bluetoothctl", "show"}).out.find("Powered: yes") != std::string::npos ? "true" : "false";
    if (what == "command" && setting.id == "system.name") return trim(read("/etc/hostname"));
    if (what == "command" && setting.id == "time.zone") {
        std::error_code problem;
        const std::string target = fs::read_symlink("/etc/localtime", problem).string();
        const auto at = target.find("zoneinfo/");
        return at == std::string::npos ? "" : target.substr(at + 9);
    }
    if (what == "command" && setting.id == "time.network") return trim(run({"timedatectl", "show", "--property=NTP", "--value"}).out) == "yes" ? "true" : "false";
    if (what == "program") {
        GAppInfo *program = g_app_info_get_default_for_type(split(setting.list.substr(5), ',').front().c_str(), FALSE);
        const std::string name = program && g_app_info_get_id(program) ? g_app_info_get_id(program) : "";
        if (program) g_object_unref(program);
        return name;
    }
    if (what == "startup") {
        const std::string mine = read(config() / "autostart" / from.b);
        const std::string hidden = ini_value(mine.empty() ? read(fs::path("/etc/xdg/autostart") / from.b) : mine, "Desktop Entry", "Hidden", found);
        return hidden == "true" ? "false" : "true";
    }
    return "";
}

// --- Changing

// A saved profile can come from somebody else: nothing in it is trusted.
void Engine::check(const Setting &setting, const std::string &value) const
{
    const auto no = [&](const std::string &why) { throw Error(setting.title + " : " + why, 2); };
    double amount = 0;
    if (setting.kind != Kind::choice && !plain(value)) {
        // A negative number is the only value that may start with "-".
        if (setting.kind != Kind::number || !decimal(value, amount)) no("valeur refusée.");
    }
    switch (setting.kind) {
    case Kind::toggle:
        if (value != "true" && value != "false") no("il faut true ou false.");
        break;
    case Kind::choice: {
        const auto list = options(setting);
        if (std::none_of(list.begin(), list.end(), [&](const Option &option) { return option.value == value; })) no("choix inconnu ou pas installé : " + value);
        break;
    }
    case Kind::number:
        if (!decimal(value, amount) || amount < setting.low || amount > setting.high) no("il faut un nombre de " + decimal(setting.low) + " à " + decimal(setting.high) + ".");
        break;
    case Kind::font: {
        const auto space = value.rfind(' ');
        if (space == std::string::npos || space == 0 || !decimal(value.substr(space + 1), amount) || amount < 5 || amount > 40 || value.find(',') != std::string::npos) no("il faut une police et une taille de 5 à 40, comme « Inter 10 ».");
        break;
    }
    case Kind::color:
        if (!color(value)) no("il faut une couleur comme #35a854.");
        break;
    case Kind::picture: {
        std::error_code problem;
        if (value.front() != '/' || !fs::is_regular_file(value, problem) || value.find('\'') != std::string::npos || value.find('\\') != std::string::npos) no("image introuvable : " + value);
        break;
    }
    case Kind::text:
        if (setting.id == "system.name" && (!hostname(value) || value.size() > 63)) no("lettres, chiffres et tirets seulement.");
        if (value.size() > 200) no("texte trop long.");
        break;
    }
}

std::string Engine::original(const std::string &id) const
{
    for (const auto &line : lines(read(originals()))) {
        const auto tab = line.find('\t');
        if (tab != std::string::npos && line.compare(0, tab, id) == 0) return line.substr(tab + 1);
    }
    return "";
}

std::vector<std::string> Engine::changed() const
{
    std::vector<std::string> result;
    for (const auto &line : lines(read(originals())))
        if (const auto tab = line.find('\t'); tab != std::string::npos) result.push_back(line.substr(0, tab));
    return result;
}

void Engine::set(const std::string &id, const std::string &value, bool remember)
{
    const Setting setting = find(id);
    check(setting, value);
    const auto known = changed();
    if (remember && !setting.gesture && std::find(known.begin(), known.end(), id) == known.end()) {
        // Nothing after the name means that it had no value at all.
        const std::string before = get(setting);
        if (before.empty() || plain(before)) write(originals(), read(originals()) + id + "\t" + before + "\n");
    }
    apply(setting, value);
}

void Engine::reset(const std::string &id)
{
    const auto known = changed();
    if (std::find(known.begin(), known.end(), id) == known.end()) return;
    const Setting setting = find(id);
    const Source &from = source(setting);
    // It knows by itself what NEXORA came with.
    if (from.a == "login") return administrator({"reset", from.b});
    const std::string before = original(id);
    if (!before.empty()) return apply(setting, before);
    if (from.how != Source::How::xfconf || !bus_) return;
    if (GVariant *answer = g_dbus_connection_call_sync(bus_, "org.xfce.Xfconf", "/org/xfce/Xfconf", "org.xfce.Xfconf", "ResetProperty",
            g_variant_new("(ssb)", from.a.c_str(), path(from.a, from.b).c_str(), FALSE), nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, nullptr)) g_variant_unref(answer);
    forget_cache();
}

void Engine::reset_login() { administrator({"reset", "all"}); }

// Not with "xfce4-panel --restart": while the taskbar is itself starting, that
// command opens a question on the screen and waits for an answer, and so did we.
void Engine::restart_panel()
{
    const auto owner = [&]() -> std::string {
        GVariant *answer = g_dbus_connection_call_sync(bus_, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner",
            g_variant_new("(s)", "org.xfce.Panel"), G_VARIANT_TYPE("(s)"), G_DBUS_CALL_FLAGS_NONE, 2000, nullptr, nullptr);
        if (!answer) return "";
        const char *name = nullptr;
        g_variant_get(answer, "(&s)", &name);
        const std::string copy = name;
        g_variant_unref(answer);
        return copy;
    };
    if (!bus_ || !run({"pgrep", "-u", std::to_string(getuid()), "-x", "xfce4-panel"}).ok()) return;
    std::string old;
    for (int tries = 0; tries < 50 && (old = owner()).empty(); tries++) g_usleep(100000);
    if (old.empty()) return;
    GVariant *answer = g_dbus_connection_call_sync(bus_, "org.xfce.Panel", "/org/xfce/Panel", "org.xfce.Panel", "Terminate",
        g_variant_new("(b)", TRUE), nullptr, G_DBUS_CALL_FLAGS_NO_AUTO_START, 3000, nullptr, nullptr);
    if (answer) g_variant_unref(answer);
    // Come back only when the new one is there: the next change may need it.
    for (int tries = 0; tries < 50; tries++) {
        const std::string now = owner();
        if (!now.empty() && now != old) break;
        g_usleep(100000);
    }
}

void Engine::apply(const Setting &setting, const std::string &value)
{
    const Source &to = source(setting);
    if (to.how == Source::How::xfconf) {
        const auto sizes = [&] { return xfconf_text("xfce4-panel", "@panel1/size") + " " + xfconf_text("xfce4-panel", "@panel2/size"); };
        const std::string before = sizes();
        xfconf_set(to.a, to.b, to.c, value);
        // After a change of scale the taskbar grows by one pixel, then shrinks, to
        // draw itself again. A size read in between would be noted as the real one.
        if (to.b == "/Gdk/WindowScalingFactor")
            for (int tries = 0, calm = 0; tries < 30 && calm < 8; tries++) {
                g_usleep(100000);
                forget_cache();
                calm = sizes() == before ? calm + 1 : 0;
            }
    }
    if (to.how == Source::How::kconf) {
        const auto keys = split(to.c, '|');
        if (keys.size() == 2) {
            const auto bar = value.find('|');
            kconf_set(to.a, to.b, keys[0], value.substr(0, bar));
            kconf_set(to.a, to.b, keys[1], value.substr(bar + 1));
        } else kconf_set(to.a, to.b, to.c, setting.kind == Kind::font ? font_to_kde(value) : value);
    }
    if (to.how == Source::How::panel) {
        // Only words from our own lists and numbers can get in this script.
        const bool bare = setting.kind == Kind::number || setting.kind == Kind::toggle;
        plasma_script("panels()[" + to.a + "]." + to.b + " = " + (bare ? value : "'" + value + "'"));
    }
    if (to.how == Source::How::special) special_set(setting, to, value);
}

void Engine::apply_dark(bool dark)
{
    if (desktop_ == Desktop::xfce) {
        const std::string borders = xfconf_text("xfwm4", "/general/theme");
        const bool large = borders.size() > 7 && borders.compare(borders.size() - 7, 7, "-xhdpi") == 0;
        const std::string theme = dark ? "Orchis-Dark" : "Orchis-Light";
        xfconf_set("xsettings", "/Net/ThemeName", "string", theme);
        xfconf_set("xsettings", "/Net/IconThemeName", "string", dark ? "NEXORA-Dark" : "NEXORA-Light");
        xfconf_set("xfwm4", "/general/theme", "string", theme + (large ? "-xhdpi" : ""));
        xfconf_set("xfce4-panel", "/panels/dark-mode", "bool", dark ? "true" : "false");
        // The text of the taskbar follows the theme. On a taskbar painted for the
        // other mode nobody could read it.
        for (const auto &[id, number] : {std::pair<std::string, std::string> {"bar.color", "1"}, {"bar2.color", "2"}}) {
            const auto fits = [&](const std::string &paint) {
                const auto [red, green, blue] = parts(paint);
                return (red * 3 + green * 6 + blue < 1280) == dark;
            };
            try {
                const std::string now = special_get(find(id), {Source::How::special, "panel-color", number, ""}), first = original(id);
                if (xfconf_text("xfce4-panel", "@panel" + number + "/background-style") != "1" || !color(now) || fits(now)) continue;
                set(id, color(first) && fits(first) ? first : dark ? "#212424" : "#f2f5f4");
            } catch (const Error &) {
                // This layout has only one taskbar.
            }
        }
    } else {
        must({"plasma-apply-colorscheme", dark ? "BreezeDark" : "BreezeLight"});
        must({"plasma-apply-desktoptheme", dark ? "breeze-dark" : "breeze-light"});
        run({"/usr/lib/plasma-changeicons", dark ? "NEXORA-Dark" : "NEXORA-Light"});
        run({"gsettings", "set", "org.gnome.desktop.interface", "gtk-theme", dark ? "Breeze-Dark" : "Breeze"});
    }
    // Firefox and the recent programs ask for this one. Not everybody has it.
    run({"gsettings", "set", "org.gnome.desktop.interface", "color-scheme", dark ? "prefer-dark" : "prefer-light"});
    files_.clear();
}

// A whole look at once. Each part stays a normal setting, that can be changed
// or put back afterwards.
void Engine::apply_style(const std::string &name)
{
    struct Style { const char *layout, *look, *xfce_buttons, *plasma_buttons, *title, *accent, *dark, *effects; };
    static const std::map<std::string, Style> styles = {
        {"nexora", {"default", "org.nexora.desktop", "|HMC", "|IAX", "center", "#35a854", "true", "true"}},
        {"windows", {"centered", "org.nexora.desktop", "O|HMC", "M|IAX", "left", "#0078d4", "true", "true"}},
        {"mac", {"dock", "org.nexora.dock", "CHM|", "XIA|", "center", "#0a84ff", "false", "true"}},
        {"light", {"default", "org.nexora.desktop", "|HMC", "|IAX", "left", "#5a7a8c", "true", "false"}}};
    const Style &style = styles.at(name);
    if (desktop_ == Desktop::xfce) {
        const auto known = layout_list();
        if (installed("nexora-customize") && std::any_of(known.begin(), known.end(), [&](const Option &option) { return option.value == style.layout; })) must({"nexora-customize", "--layout", style.layout});
        forget_cache();
    } else {
        const auto charge = [&] { try { return battery_script("print(String(tray.readConfig('showPercentage', false)));"); } catch (const Error &) { return std::string(); } };
        const bool percent = starts(charge(), "true");
        must({"plasma-apply-lookandfeel", "--apply", style.look, "--resetLayout"});
        // This makes new bars, where the battery arrives a little later.
        for (int i = 0; percent && i < 20 && charge().empty(); i++) g_usleep(G_USEC_PER_SEC / 4);
        if (percent && !charge().empty()) set("battery.percent", "true", false);
    }
    files_.clear();
    set("look.dark", style.dark);
    set("look.accent", style.accent);
    set("windows.buttons", desktop_ == Desktop::xfce ? style.xfce_buttons : style.plasma_buttons);
    if (desktop_ == Desktop::xfce) {
        set("windows.title", style.title);
        set("effects.all", style.effects);
    } else {
        set("effects.blur", style.effects);
        set("effects.speed", std::string(style.effects) == "true" ? "1" : "0");
    }
}

void Engine::special_set(const Setting &setting, const Source &to, const std::string &value)
{
    const bool xfce = desktop_ == Desktop::xfce;
    const std::string &what = to.a;
    if (what == "style") return apply_style(value);
    if (what == "layout") {
        must({"nexora-customize", "--layout", value});
        forget_cache();
    } else if (what == "dark") apply_dark(value == "true");
    else if (what == "accent") {
        if (!xfce) {
            const auto [red, green, blue] = parts(lower(value));
            const std::string numbers = std::to_string(red) + "," + std::to_string(green) + "," + std::to_string(blue);
            // The command paints the open windows, but does not always note the colour.
            must({"plasma-apply-colorscheme", "--accent-color", value});
            kconf_set("kdeglobals", "General", "AccentColor", numbers);
        }
        else {
            const fs::path file = config() / "gtk-3.0" / "gtk.css";
            write(file, change_accent(read(file), lower(value)));
            // GTK reads this file when a program starts. The taskbar is always there.
            restart_panel();
        }
        files_.clear();
    } else if (what == "wallpaper" || what == "wallpaper-style") {
        if (!xfce) return must({"plasma-apply-wallpaperimage", value});
        const std::string end = what == "wallpaper" ? "/last-image" : "/image-style";
        std::vector<std::string> keys;
        for (const auto &[key, old] : channel("xfce4-desktop"))
            if (starts(key, "/backdrop/") && key.size() > end.size() && key.compare(key.size() - end.size(), end.size(), end) == 0) keys.push_back(key);
        // Before its first start the desktop has not written the name of the screen.
        if (what == "wallpaper-style")
            for (const auto &[key, old] : channel("xfce4-desktop"))
                if (const auto at = key.rfind("/last-image"); at != std::string::npos && starts(key, "/backdrop/")) keys.push_back(key.substr(0, at) + end);
        if (keys.empty()) throw Error("Le bureau n'a pas encore d'écran connu. Reconnecte-toi, puis réessaie.");
        for (const auto &key : keys) xfconf_set("xfce4-desktop", key, what == "wallpaper" ? "string" : "int", value);
    } else if (what == "night") {
        xfconf_set("nexora-night", "/on", "bool", value);
        // The one that already runs sees the change and stops by itself. A new one
        // must outlive this program and the terminal it may come from.
        const char *command[] = {"nexora-night", nullptr};
        if (value == "true")
            g_spawn_async("/", const_cast<char **>(command), nullptr, static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL),
                +[](gpointer) { setsid(); }, nullptr, nullptr, nullptr);
    } else if (what == "battery-percent") {
        battery_script("tray.writeConfig('showPercentage', " + std::string(value == "true" ? "true" : "false") + ");");
        // The battery reads its settings once, when it starts. The tray takes it
        // away and brings it back with the power service of Plasma. If that fails,
        // the change shows at the next login.
        run({"systemctl", "--user", "try-restart", "plasma-powerdevil.service"});
    } else if (what == "panel-place") {
        const std::string panel = "@panel" + to.b;
        long length = 100;
        number(xfconf_text("xfce4-panel", panel + "/length"), 1, 100, length);
        const bool upright = value == "left" || value == "right", whole = length >= 100;
        const int place = value == "top" ? (whole ? 11 : 9) : value == "bottom" ? (whole ? 12 : 10) : value == "left" ? (whole ? 5 : 7) : (whole ? 1 : 3);
        xfconf_set("xfce4-panel", panel + "/mode", "uint", upright ? "1" : "0");
        xfconf_set("xfce4-panel", panel + "/position", "string", "p=" + std::to_string(place) + ";x=0;y=0");
    } else if (what == "panel-color" || what == "panel-alpha") {
        Setting other = setting;
        const std::string paint = what == "panel-color" ? value : special_get(other, {Source::How::special, "panel-color", to.b, ""});
        const std::string alpha = what == "panel-alpha" ? value : special_get(other, {Source::How::special, "panel-alpha", to.b, ""});
        const auto [red, green, blue] = parts(paint.empty() ? "#212424" : paint);
        double amount = 100;
        decimal(alpha, amount);
        GVariantBuilder list;
        g_variant_builder_init(&list, G_VARIANT_TYPE("av"));
        for (const double part : {red / 255.0, green / 255.0, blue / 255.0, amount / 100}) g_variant_builder_add(&list, "v", g_variant_new_double(part));
        xfconf_write("xfce4-panel", "@panel" + to.b + "/background-rgba", g_variant_builder_end(&list));
        xfconf_set("xfce4-panel", "@panel" + to.b + "/background-style", "uint", "1");
    } else if (what == "cursor") {
        // It does not know every theme that is there: those wait for the next session.
        if (!run({"plasma-apply-cursortheme", value}).ok()) kconf_set("kcminputrc", "Mouse", "cursorTheme", value);
        files_.clear();
    } else if (what == "scheme") must({"plasma-apply-colorscheme", value});
    else if (what == "icons") must({"/usr/lib/plasma-changeicons", value});
    else if (what == "plasma-style") must({"plasma-apply-desktoptheme", value});
    else if (what == "login" && to.b == "wallpaper") {
        // Read here, with the rights of the person: the other side only gets the
        // picture itself, never a name to open.
        std::error_code problem;
        if (fs::file_size(value, problem) > 25 * 1024 * 1024 || problem) throw Error("Cette image est trop lourde : 25 Mo au maximum.", 2);
        administrator({"picture"}, read(value));
    } else if (what == "login") administrator({"set", to.b, value});
    else if (what == "power") must({"powerprofilesctl", "set", value});
    else if (what == "volume") must({"wpctl", "set-volume", "@DEFAULT_AUDIO_SINK@", value + "%"});
    else if (what == "sound") must({"wpctl", "set-mute", "@DEFAULT_AUDIO_SINK@", value == "true" ? "0" : "1"});
    else if (what == "wifi") must({"nmcli", "radio", "wifi", value == "true" ? "on" : "off"});
    else if (what == "bluetooth") must({"bluetoothctl", "power", value == "true" ? "on" : "off"});
    // These ask for the password by themselves.
    else if (setting.id == "system.name") must({"hostnamectl", "set-hostname", value});
    else if (setting.id == "time.zone") must({"timedatectl", "set-timezone", value});
    else if (setting.id == "time.network") must({"timedatectl", "set-ntp", value});
    else if (what == "program") {
        GDesktopAppInfo *program = g_desktop_app_info_new(value.c_str());
        if (!program) throw Error("Programme introuvable : " + value);
        bool good = true;
        for (const auto &type : split(setting.list.substr(5), ',')) good = g_app_info_set_as_default_for_type(G_APP_INFO(program), type.c_str(), nullptr) && good;
        g_object_unref(program);
        if (!good) throw Error("Le programme par défaut n'a pas pu être enregistré.");
    } else if (what == "startup") {
        const fs::path mine = config() / "autostart" / to.b;
        std::string text = read(mine);
        if (text.empty()) text = read(fs::path("/etc/xdg/autostart") / to.b);
        std::string result;
        for (const auto &line : lines(text)) {
            if (starts(line, "Hidden=")) continue;
            result += line + "\n";
            if (line == "[Desktop Entry]") result += std::string("Hidden=") + (value == "true" ? "false" : "true") + "\n";
        }
        write(mine, result);
    }
    files_.clear();
}

// --- Profiles

std::string Engine::save_profile()
{
    std::string text = "# NEXORA settings 1\n";
    for (const auto &setting : available()) {
        if (!setting.personal || setting.gesture) continue;
        const std::string value = get(setting);
        if (plain(value)) text += setting.id + "\t" + value + "\n";
    }
    return text;
}

std::vector<std::string> Engine::load_profile(const std::string &text)
{
    const auto all = lines(text);
    if (all.empty() || !starts(all[0], "# NEXORA settings")) throw Error("Ce fichier n'est pas un profil NEXORA.", 2);
    available();
    std::vector<std::string> problems;
    for (const auto &line : all) {
        const auto tab = line.find('\t');
        if (line.empty() || line[0] == '#' || tab == std::string::npos) continue;
        const std::string id = line.substr(0, tab), value = line.substr(tab + 1);
        try {
            const Setting setting = find(id);
            if (!setting.personal || setting.gesture) throw Error("Réglage refusé dans un profil : " + id);
            if (get(setting) != value) set(id, value);
        } catch (const Error &error) {
            problems.push_back(error.what());
        }
    }
    return problems;
}

}
