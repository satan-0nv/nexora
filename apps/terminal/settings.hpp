#pragma once

#include <array>
#include <string>
#include <vector>

namespace nexora::terminal {

struct Theme {
    const char *id;
    const char *name;
    const char *foreground;
    const char *background;
    const char *cursor;
    std::array<const char *, 16> palette;
};

struct Settings {
    std::string theme = "nexora";
    std::string font = "JetBrains Mono 11";
    std::string cursor = "block";
    int opacity = 100;
    int scrollback = 10000;
    bool warn_paste = true;
    bool bell = false;

    void load();
    void save() const;
};

const std::vector<Theme> &themes();
const Theme &theme(const std::string &id);

}
