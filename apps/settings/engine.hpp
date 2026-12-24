#pragma once

#include <functional>
#include <gio/gio.h>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace nexora::settings {

enum class Desktop { xfce, plasma, other };
enum class Kind { toggle, choice, number, text, font, color, picture };

struct Option {
    std::string value, label;
};

// Where a desktop keeps a setting.
//   xfconf   channel, property, type (string, int, uint, bool, double, percent)
//   kconf    file, group, key
//   panel    number of the Plasma panel, property
//   special  name of a function in engine.cpp
struct Source {
    enum class How { none, xfconf, kconf, panel, special } how = How::none;
    std::string a, b, c;
};

struct Setting {
    std::string id, page, section, title, help;
    Kind kind = Kind::toggle;
    std::string standard;
    Source xfce, plasma;
    std::vector<Option> options;
    // Choices that depend on what is installed: "themes", "icons", "zones"...
    std::string list;
    double low = 0, high = 0;
    std::string unit, words;
    // Kept in a saved profile. The name of the PC or its volume are not.
    bool personal = true;
    // Something that is done rather than kept, such as applying a whole style.
    bool gesture = false;
};

// Opens a window of the desktop, for what has too many details for a simple list.
struct Tool {
    std::string page, title, help, words;
    std::vector<std::vector<std::string>> commands;
};

struct Page {
    std::string id, title, icon;
};

const std::vector<Page> &pages();
const std::vector<Setting> &catalog();
const std::vector<Tool> &tools();

Desktop current_desktop();
std::string font_from_kde(const std::string &text);
std::string font_to_kde(const std::string &text);
std::string ini_value(const std::string &text, const std::string &group, const std::string &key, bool &found);
std::string change_accent(const std::string &css, const std::string &color);
bool plain(const std::string &text);

class Engine {
public:
    explicit Engine(Desktop desktop = current_desktop());
    ~Engine();
    Engine(const Engine &) = delete;
    Engine &operator=(const Engine &) = delete;

    Desktop desktop() const { return desktop_; }
    // Everything that can be changed on this desktop, with what is installed.
    std::vector<Setting> available();
    const Setting &find(const std::string &id);
    std::vector<Option> options(const Setting &setting) const;

    std::string get(const Setting &setting);
    // "remember" is off for what NEXORA itself chooses: "reset" must come back to
    // that, not to what was there before NEXORA.
    void set(const std::string &id, const std::string &value, bool remember = true);
    // The value from before the first change made here. Empty when never changed.
    std::string original(const std::string &id) const;
    void reset(const std::string &id);
    std::vector<std::string> changed() const;

    std::string save_profile();
    // Gives back what could not be applied.
    std::vector<std::string> load_profile(const std::string &text);
    void forget_cache();
    void restart_panel();
    // The whole login screen at once: one password instead of one per setting.
    void reset_login();

private:
    Desktop desktop_;
    GDBusConnection *bus_ = nullptr;
    std::map<std::string, std::map<std::string, GVariant *>> channels_;
    std::map<std::string, std::string> files_;
    std::vector<Setting> list_;

    const Source &source(const Setting &setting) const;
    bool ready(const Setting &setting);
    void check(const Setting &setting, const std::string &value) const;
    void apply(const Setting &setting, const std::string &value);

    std::map<std::string, GVariant *> &channel(const std::string &name);
    std::string path(const std::string &channel, const std::string &property);
    GVariant *xfconf(const std::string &channel, const std::string &property);
    std::string xfconf_text(const std::string &channel, const std::string &property);
    void xfconf_write(const std::string &channel, const std::string &property, GVariant *value);
    void xfconf_set(const std::string &channel, const std::string &property, const std::string &type, const std::string &value);
    std::string kconf(const std::string &file, const std::string &group, const std::string &key, bool &found);
    void kconf_set(const std::string &file, const std::string &group, const std::string &key, const std::string &value);
    std::string plasma_script(const std::string &script);
    std::string battery_script(const std::string &then);

    std::string special_get(const Setting &setting, const Source &from);
    void special_set(const Setting &setting, const Source &to, const std::string &value);
    void apply_style(const std::string &name);
    void apply_dark(bool dark);
    std::vector<Setting> startup_programs() const;
};

}
