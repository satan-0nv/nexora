#include "settings/engine.hpp"

#include <algorithm>
#include <iostream>
#include <set>

using namespace nexora::settings;

namespace {

int failed = 0;

void check(const std::string &name, bool good)
{
    std::cout << (good ? "ok   " : "FAIL ") << name << '\n';
    failed += !good;
}

bool has(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }

void list()
{
    std::set<std::string> known, xfce, plasma;
    for (const auto &page : pages()) known.insert(page.id);
    std::string bad;
    for (const auto &setting : catalog()) {
        const bool here = setting.xfce.how != Source::How::none, there = setting.plasma.how != Source::How::none;
        if ((here && !xfce.insert(setting.id).second) || (there && !plasma.insert(setting.id).second)) bad += " twice:" + setting.id;
        if (!here && !there) bad += " nowhere:" + setting.id;
        if (!known.count(setting.page) || setting.section.empty() || setting.title.empty()) bad += " unnamed:" + setting.id;
        if (setting.kind == Kind::choice && setting.list.empty() && setting.options.size() < 2) bad += " no choice:" + setting.id;
        if (setting.kind == Kind::number && setting.low >= setting.high) bad += " range:" + setting.id;
        if (setting.kind == Kind::choice && setting.list.empty() && !setting.gesture
            && std::none_of(setting.options.begin(), setting.options.end(), [&](const Option &option) { return option.value == setting.standard; })) bad += " standard:" + setting.id;
    }
    check("list: every setting is complete" + bad, bad.empty());
    for (const auto &tool : tools()) check("tool: " + tool.title, known.count(tool.page) && !tool.commands.empty());
    std::cout << "SETTINGS xfce " << xfce.size() << ", plasma " << plasma.size() << '\n';
}

void files()
{
    bool found = false;
    const std::string text = "[A]\nkey=1\n[A][B]\nkey = two \n[C]\n# key=no\nother=x\n";
    check("ini: group inside a group", ini_value(text, "A][B", "key", found) == "two" && found && ini_value(text, "A", "key", found) == "1");
    check("ini: missing is not empty", ini_value(text, "C", "key", found).empty() && !found);
    check("font: read from Plasma", font_from_kde("Inter,10,-1,5,600,0,0") == "Inter Semi-Bold 10" && font_from_kde("JetBrains Mono,10,-1,5,400") == "JetBrains Mono 10" && font_from_kde("").empty());
    check("font: there and back", font_from_kde(font_to_kde("Noto Sans Bold 11")) == "Noto Sans Bold 11" && font_from_kde(font_to_kde("Inter 10")) == "Inter 10");

    const std::string css = "/* mine */\n@define-color accent_color #5cc479;\n@define-color accent_bg_color #35A854;\na { color: #35a854; background: rgba(53, 168, 84, 0.35); }\nb { color: #ffffff; }\n";
    const std::string blue = change_accent(css, "#0078d4");
    check("accent: changed everywhere", has(blue, "accent_bg_color #0078d4;") && has(blue, "a { color: #0078d4; background: rgba(0, 120, 212, 0.35)") && !has(blue, "35a854") && !has(blue, "35A854") && !has(blue, "5cc479"));
    check("accent: the rest is left alone", has(blue, "/* mine */") && has(blue, "b { color: #ffffff; }"));
    check("accent: can change again", has(change_accent(blue, "#35a854"), "a { color: #35a854; background: rgba(53, 168, 84,"));
    const std::string own = change_accent("window { margin: 0; }\n", "#0078d4");
    check("accent: a file without our colour keeps its content", has(own, "window { margin: 0; }") && has(own, "accent_bg_color #0078d4;"));
}

void trust()
{
    check("trust: strange values", !plain("") && !plain("-x") && !plain("a\nb") && !plain(std::string("a\0b", 3)) && !plain("\xff") && plain("Été 2026"));
    Engine nowhere(Desktop::other);
    bool refused = false;
    try { nowhere.load_profile("rm -rf\n"); } catch (const std::exception &) { refused = true; }
    check("trust: a file that is not a profile", refused);
    const auto problems = nowhere.load_profile("# NEXORA settings 1\nlook.dark\ttrue\nnothing\tx\n");
    check("trust: unknown settings are reported, not applied", problems.size() == 2);
}

}

int main()
{
    list();
    files();
    trust();
    return failed ? 1 : 0;
}
