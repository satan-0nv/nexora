#include "terminal/settings.hpp"

#include <algorithm>
#include <glib.h>

namespace nexora::terminal {

namespace {

std::string path()
{
    return std::string(g_get_user_config_dir()) + "/nexora/terminal.conf";
}

}

const std::vector<Theme> &themes()
{
    static const std::vector<Theme> all = {
        {"nexora", "NEXORA", "#d7e4dc", "#141c1f", "#7ed98b",
         {"#263238", "#f2777a", "#6fcf87", "#f0c674", "#6fb3e0", "#c792ea", "#4fc9b0", "#cfd8d3", "#546e7a", "#ff9ea0", "#9be8a8", "#ffdd94", "#9cd0f2", "#dcb8f5", "#86e4d1", "#ffffff"}},
        {"nuit", "Nuit", "#c8d3f5", "#1a1d2e", "#82aaff",
         {"#2a2f4a", "#ff757f", "#c3e88d", "#ffc777", "#82aaff", "#c099ff", "#86e1fc", "#c8d3f5", "#545c7e", "#ff98a4", "#d6f5a9", "#ffd89b", "#a8c4ff", "#d5bdff", "#b0eeff", "#ffffff"}},
        {"noir", "Noir", "#e6e6e6", "#000000", "#ffffff",
         {"#1c1c1c", "#ff5f56", "#5af78e", "#f3f99d", "#57c7ff", "#ff6ac1", "#9aedfe", "#e6e6e6", "#686868", "#ff8a84", "#8afbb0", "#f8fcc4", "#8fd9ff", "#ff9ad5", "#c2f5ff", "#ffffff"}},
        {"braise", "Braise", "#ebdbb2", "#282420", "#fe8019",
         {"#3c3630", "#fb4934", "#b8bb26", "#fabd2f", "#83a598", "#d3869b", "#8ec07c", "#ebdbb2", "#928374", "#ff7a68", "#d2d65a", "#ffd36b", "#a9c5ba", "#e6aebd", "#b0dba0", "#fff4d6"}},
        {"clair", "Clair", "#2b3a35", "#f7faf8", "#1f8f63",
         {"#2b3a35", "#c4313b", "#1f7a4d", "#8f6400", "#1f64b0", "#8b3fa8", "#0f7a78", "#7d8b85", "#55645e", "#a81f2b", "#14643d", "#744f00", "#154f91", "#722c8d", "#086360", "#17211d"}},
    };
    return all;
}

const Theme &theme(const std::string &id)
{
    const auto found = std::find_if(themes().begin(), themes().end(), [&](const Theme &item) { return id == item.id; });
    return found == themes().end() ? themes().front() : *found;
}

void Settings::load()
{
    GKeyFile *file = g_key_file_new();
    if (g_key_file_load_from_file(file, path().c_str(), G_KEY_FILE_NONE, nullptr)) {
        const auto text = [&](const char *name, std::string &value) {
            char *found = g_key_file_get_string(file, "Terminal", name, nullptr);
            if (found && *found) value = found;
            g_free(found);
        };
        const auto whole = [&](const char *name, int &value, int low, int high) {
            GError *error = nullptr;
            const int found = g_key_file_get_integer(file, "Terminal", name, &error);
            if (!error) value = std::clamp(found, low, high);
            g_clear_error(&error);
        };
        const auto yes = [&](const char *name, bool &value) {
            GError *error = nullptr;
            const bool found = g_key_file_get_boolean(file, "Terminal", name, &error);
            if (!error) value = found;
            g_clear_error(&error);
        };
        text("Theme", theme);
        text("Font", font);
        text("Cursor", cursor);
        whole("Opacity", opacity, 40, 100);
        whole("Scrollback", scrollback, 100, 1000000);
        yes("WarnPaste", warn_paste);
        yes("Bell", bell);
    }
    g_key_file_free(file);
}

void Settings::save() const
{
    const std::string folder = std::string(g_get_user_config_dir()) + "/nexora";
    g_mkdir_with_parents(folder.c_str(), 0700);
    GKeyFile *file = g_key_file_new();
    g_key_file_load_from_file(file, path().c_str(), G_KEY_FILE_NONE, nullptr);
    g_key_file_set_string(file, "Terminal", "Theme", theme.c_str());
    g_key_file_set_string(file, "Terminal", "Font", font.c_str());
    g_key_file_set_string(file, "Terminal", "Cursor", cursor.c_str());
    g_key_file_set_integer(file, "Terminal", "Opacity", opacity);
    g_key_file_set_integer(file, "Terminal", "Scrollback", scrollback);
    g_key_file_set_boolean(file, "Terminal", "WarnPaste", warn_paste);
    g_key_file_set_boolean(file, "Terminal", "Bell", bell);
    GError *error = nullptr;
    if (!g_key_file_save_to_file(file, path().c_str(), &error)) {
        g_printerr("nexora-terminal: %s\n", error->message);
        g_error_free(error);
    }
    g_key_file_free(file);
}

}
