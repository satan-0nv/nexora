#include "common/async.hpp"
#include "common/process.hpp"
#include "common/text.hpp"
#include "settings/engine.hpp"

#include <algorithm>
#include <deque>
#include <filesystem>
#include <gtk/gtk.h>
#include <memory>

namespace {

using namespace nexora::settings;
namespace fs = std::filesystem;

const char *const style =
    ".ns-side { background: alpha(currentColor, .04); }"
    ".ns-side row { border-radius: 8px; margin: 1px 8px; padding: 8px 10px; }"
    ".ns-title { font-size: 1.7em; font-weight: 700; }"
    ".ns-section { font-weight: 700; margin-top: 10px; }"
    ".ns-card { border-radius: 12px; background: alpha(currentColor, .05); }"
    ".ns-card > row, .ns-row { padding: 10px 14px; }"
    ".ns-name { font-weight: 600; }"
    ".ns-wall { padding: 3px; border-radius: 10px; }";

struct App {
    GtkWidget *window = nullptr, *side = nullptr, *search = nullptr, *scroll = nullptr, *page = nullptr;
    GtkWidget *bar = nullptr, *message = nullptr, *undo = nullptr;
    std::unique_ptr<Engine> engine;
    std::vector<Setting> settings;
    std::string current = "system";
    // One change at a time, in order. Moving a slider makes many: only its last
    // position is worth applying.
    std::deque<std::pair<std::string, std::string>> waiting;
    bool working = false, filling = false;
    std::string undo_id, undo_value;
};

App app;

void show_page();

GtkWidget *label(const std::string &text, const char *name)
{
    GtkWidget *widget = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(widget), 0);
    gtk_label_set_line_wrap(GTK_LABEL(widget), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(widget), PANGO_WRAP_WORD_CHAR);
    if (name) gtk_style_context_add_class(gtk_widget_get_style_context(widget), name);
    return widget;
}

void say(const std::string &text, GtkMessageType type)
{
    gtk_info_bar_set_message_type(GTK_INFO_BAR(app.bar), type);
    gtk_label_set_text(GTK_LABEL(app.message), nexora::trim(text).c_str());
    gtk_widget_set_visible(app.undo, type == GTK_MESSAGE_INFO && !app.undo_id.empty());
    gtk_widget_set_visible(app.bar, !text.empty());
}

const Setting *find(const std::string &id)
{
    const auto found = std::find_if(app.settings.begin(), app.settings.end(), [&](const Setting &setting) { return setting.id == id; });
    return found == app.settings.end() ? nullptr : &*found;
}

std::string value_of(const Setting &setting)
{
    try { return app.engine->get(setting); } catch (const std::exception &) { return ""; }
}

// Shows the page again with what the desktop really has now.
void reload()
{
    app.engine = std::make_unique<Engine>();
    app.settings = app.engine->available();
    show_page();
}

// Some changes move others: the page is only drawn again for these.
bool wide(const std::string &id)
{
    return id == "login.wallpaper" || id == "login.color" || id == "look.style" || id == "look.dark" || id == "bar.layout" || id == "look.scheme" || nexora::split(id, '.').back() == "place";
}

void work()
{
    if (app.working || app.waiting.empty()) return;
    app.working = true;
    const auto [id, value] = app.waiting.front();
    app.waiting.pop_front();
    const Setting *setting = find(id);
    const std::string before = setting && !setting->gesture ? value_of(*setting) : "", title = setting ? setting->title : id;
    nexora::start({"/usr/bin/nexora-settings", "set", id, value}, "", [id, before, title](int code, const std::string &, const std::string &err) {
        app.working = false;
        app.engine->forget_cache();
        if (code == 0) {
            app.undo_id = before.empty() ? "" : id;
            app.undo_value = before;
            say(title + " : c'est changé.", GTK_MESSAGE_INFO);
        } else {
            app.undo_id.clear();
            say(err.empty() ? title + " : le changement a échoué." : err, GTK_MESSAGE_ERROR);
        }
        if (app.waiting.empty() && (code != 0 || wide(id))) reload();
        work();
    });
}

void change(const std::string &id, const std::string &value)
{
    if (app.filling) return;
    for (auto &[other, wanted] : app.waiting)
        if (other == id) {
            wanted = value;
            return;
        }
    app.waiting.emplace_back(id, value);
    work();
}

const char *id_of(gpointer widget) { return static_cast<const char *>(g_object_get_data(G_OBJECT(widget), "id")); }
void set_id(GtkWidget *widget, const std::string &id) { g_object_set_data_full(G_OBJECT(widget), "id", g_strdup(id.c_str()), g_free); }

// Waits until the hand stops: a change per pixel would keep the PC busy.
void later(GtkWidget *widget, GSourceFunc action)
{
    const guint old = GPOINTER_TO_UINT(g_object_get_data(G_OBJECT(widget), "timer"));
    if (old) g_source_remove(old);
    g_object_ref(widget);
    g_object_set_data(G_OBJECT(widget), "timer", GUINT_TO_POINTER(g_timeout_add_full(G_PRIORITY_DEFAULT, 350, action, widget, g_object_unref)));
}

std::string color_text(const GdkRGBA &color)
{
    char text[8];
    g_snprintf(text, sizeof text, "#%02x%02x%02x", static_cast<int>(color.red * 255 + .5), static_cast<int>(color.green * 255 + .5), static_cast<int>(color.blue * 255 + .5));
    return text;
}

GtkWidget *color_control(const Setting &setting, const std::string &value)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    if (setting.id == "look.accent")
        for (const char *ready : {"#35a854", "#0078d4", "#7b5cd6", "#d6457f", "#d9534f", "#e08a2e", "#14a39a"}) {
            GtkWidget *button = gtk_button_new(), *spot = gtk_drawing_area_new();
            gtk_widget_set_size_request(spot, 18, 18);
            set_id(spot, ready);
            set_id(button, ready);
            gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
            gtk_widget_set_tooltip_text(button, ready);
            g_signal_connect(spot, "draw", G_CALLBACK(+[](GtkWidget *area, cairo_t *cairo, gpointer) -> gboolean {
                GdkRGBA color;
                gdk_rgba_parse(&color, id_of(area));
                gdk_cairo_set_source_rgba(cairo, &color);
                cairo_arc(cairo, gtk_widget_get_allocated_width(area) / 2.0, gtk_widget_get_allocated_height(area) / 2.0, 9, 0, 2 * G_PI);
                cairo_fill(cairo);
                return TRUE;
            }), nullptr);
            g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton *pressed, gpointer) { change("look.accent", id_of(pressed)); }), nullptr);
            gtk_container_add(GTK_CONTAINER(button), spot);
            gtk_box_pack_start(GTK_BOX(box), button, FALSE, FALSE, 0);
        }
    GdkRGBA color = {.2, .2, .2, 1};
    if (!value.empty()) gdk_rgba_parse(&color, value.c_str());
    GtkWidget *picker = gtk_color_button_new_with_rgba(&color);
    gtk_color_button_set_title(GTK_COLOR_BUTTON(picker), setting.title.c_str());
    gtk_widget_set_tooltip_text(picker, "Choisir une autre couleur");
    set_id(picker, setting.id);
    g_signal_connect(picker, "color-set", G_CALLBACK(+[](GtkColorButton *button, gpointer) {
        GdkRGBA chosen;
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(button), &chosen);
        change(id_of(button), color_text(chosen));
    }), nullptr);
    gtk_box_pack_start(GTK_BOX(box), picker, FALSE, FALSE, 0);
    return box;
}

GtkWidget *choice_control(const Setting &setting, const std::string &value)
{
    GtkWidget *combo = gtk_combo_box_text_new();
    const auto options = app.engine->options(setting);
    bool known = false;
    if (setting.gesture) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "", "Choisir…");
    for (const auto &option : options) {
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), option.value.c_str(), option.label.c_str());
        known = known || option.value == value;
    }
    // A value chosen elsewhere that is not in our list is shown as it is.
    if (!known && !value.empty()) gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), value.c_str(), value.c_str());
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), value.c_str());
    if (options.size() > 30) gtk_combo_box_set_wrap_width(GTK_COMBO_BOX(combo), 4);
    GList *cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(combo));
    if (cells) g_object_set(cells->data, "ellipsize", PANGO_ELLIPSIZE_END, "max-width-chars", 30, nullptr);
    g_list_free(cells);
    // Scrolling the page must not change what the mouse happens to pass over.
    gtk_widget_add_events(combo, GDK_SCROLL_MASK);
    g_signal_connect(combo, "scroll-event", G_CALLBACK(+[](GtkWidget *widget, GdkEvent *event, gpointer) -> gboolean {
        gtk_propagate_event(gtk_widget_get_parent(widget), event);
        return TRUE;
    }), nullptr);
    g_signal_connect(combo, "changed", G_CALLBACK(+[](GtkComboBox *box, gpointer) {
        const char *chosen = gtk_combo_box_get_active_id(box);
        if (chosen && *chosen) change(id_of(box), chosen);
    }), nullptr);
    return combo;
}

GtkWidget *number_control(const Setting &setting, const std::string &value)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *spin = gtk_spin_button_new_with_range(setting.low, setting.high, setting.high > 1000 ? 50 : 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), g_ascii_strtod(value.c_str(), nullptr));
    set_id(spin, setting.id);
    const auto apply = +[](gpointer data) -> gboolean {
        g_object_set_data(G_OBJECT(data), "timer", nullptr);
        change(id_of(data), std::to_string(gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(data))));
        return G_SOURCE_REMOVE;
    };
    if (setting.unit == "%") {
        GtkWidget *scale = gtk_scale_new(GTK_ORIENTATION_HORIZONTAL, gtk_spin_button_get_adjustment(GTK_SPIN_BUTTON(spin)));
        gtk_scale_set_draw_value(GTK_SCALE(scale), FALSE);
        gtk_widget_set_size_request(scale, 150, -1);
        gtk_box_pack_start(GTK_BOX(box), scale, FALSE, FALSE, 0);
        gtk_widget_add_events(scale, GDK_SCROLL_MASK);
        g_signal_connect(scale, "scroll-event", G_CALLBACK(+[](GtkWidget *widget, GdkEvent *event, gpointer) -> gboolean {
            gtk_propagate_event(gtk_widget_get_parent(widget), event);
            return TRUE;
        }), nullptr);
    }
    g_signal_connect(spin, "scroll-event", G_CALLBACK(+[](GtkWidget *widget, GdkEvent *event, gpointer) -> gboolean {
        gtk_propagate_event(gtk_widget_get_parent(widget), event);
        return TRUE;
    }), nullptr);
    g_signal_connect(spin, "value-changed", G_CALLBACK(+[](GtkWidget *widget, gpointer action) {
        if (!app.filling) later(widget, reinterpret_cast<GSourceFunc>(action));
    }), reinterpret_cast<gpointer>(apply));
    gtk_box_pack_start(GTK_BOX(box), spin, FALSE, FALSE, 0);
    if (!setting.unit.empty()) gtk_box_pack_start(GTK_BOX(box), label(setting.unit, "dim-label"), FALSE, FALSE, 0);
    return box;
}

void choose_picture(GtkButton *button, gpointer)
{
    GtkWidget *dialog = gtk_file_chooser_dialog_new("Choisir une image", GTK_WINDOW(app.window), GTK_FILE_CHOOSER_ACTION_OPEN, "Annuler", GTK_RESPONSE_CANCEL, "Choisir", GTK_RESPONSE_ACCEPT, nullptr);
    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_add_pixbuf_formats(filter);
    gtk_file_filter_set_name(filter, "Images");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);
    if (const char *pictures = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES)) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), pictures);
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        char *name = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
        if (name) change(id_of(button), name);
        g_free(name);
    }
    gtk_widget_destroy(dialog);
}

GtkWidget *picture_control(const Setting &setting, const std::string &)
{
    GtkWidget *flow = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 5);
    std::vector<std::string> files;
    std::error_code problem;
    for (const auto &item : fs::directory_iterator("/usr/share/backgrounds/nexora", problem)) files.push_back(item.path().string());
    std::sort(files.begin(), files.end());
    for (const auto &file : files) {
        // The file says small sizes to the decoder: ten full pictures would take
        // hundreds of megabytes.
        GdkPixbuf *small = gdk_pixbuf_new_from_file_at_scale(file.c_str(), 128, 72, FALSE, nullptr);
        if (!small) continue;
        GtkWidget *button = gtk_button_new();
        gtk_container_add(GTK_CONTAINER(button), gtk_image_new_from_pixbuf(small));
        g_object_unref(small);
        gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
        gtk_style_context_add_class(gtk_widget_get_style_context(button), "ns-wall");
        gtk_widget_set_tooltip_text(button, fs::path(file).stem().c_str());
        set_id(button, setting.id);
        g_object_set_data_full(G_OBJECT(button), "file", g_strdup(file.c_str()), g_free);
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton *pressed, gpointer) { change(id_of(pressed), static_cast<const char *>(g_object_get_data(G_OBJECT(pressed), "file"))); }), nullptr);
        gtk_container_add(GTK_CONTAINER(flow), button);
    }
    GtkWidget *other = gtk_button_new_with_label("Parcourir…");
    gtk_widget_set_valign(other, GTK_ALIGN_CENTER);
    set_id(other, setting.id);
    g_signal_connect(other, "clicked", G_CALLBACK(choose_picture), nullptr);
    gtk_container_add(GTK_CONTAINER(flow), other);
    return flow;
}

GtkWidget *control(const Setting &setting)
{
    const std::string value = value_of(setting);
    GtkWidget *widget = nullptr;
    switch (setting.kind) {
    case Kind::toggle:
        widget = gtk_switch_new();
        gtk_switch_set_active(GTK_SWITCH(widget), value == "true");
        g_signal_connect(widget, "notify::active", G_CALLBACK(+[](GtkSwitch *button, GParamSpec *, gpointer) { change(id_of(button), gtk_switch_get_active(button) ? "true" : "false"); }), nullptr);
        break;
    case Kind::choice: widget = choice_control(setting, value); break;
    case Kind::number: widget = number_control(setting, value); break;
    case Kind::color: widget = color_control(setting, value); break;
    case Kind::picture: widget = picture_control(setting, value); break;
    case Kind::font:
        widget = gtk_font_button_new_with_font(value.c_str());
        gtk_font_button_set_use_font(GTK_FONT_BUTTON(widget), TRUE);
        g_signal_connect(widget, "font-set", G_CALLBACK(+[](GtkFontButton *button, gpointer) {
            char *font = gtk_font_chooser_get_font(GTK_FONT_CHOOSER(button));
            std::string text = font ? font : "";
            g_free(font);
            // Pango writes "Inter, 10" for some names.
            text.erase(std::remove(text.begin(), text.end(), ','), text.end());
            change(id_of(button), text);
        }), nullptr);
        break;
    case Kind::text:
        widget = gtk_entry_new();
        gtk_entry_set_text(GTK_ENTRY(widget), value.c_str());
        gtk_entry_set_icon_from_icon_name(GTK_ENTRY(widget), GTK_ENTRY_ICON_SECONDARY, "object-select-symbolic");
        gtk_entry_set_icon_tooltip_text(GTK_ENTRY(widget), GTK_ENTRY_ICON_SECONDARY, "Appliquer (Entrée)");
        g_signal_connect(widget, "activate", G_CALLBACK(+[](GtkEntry *entry, gpointer) { change(id_of(entry), gtk_entry_get_text(entry)); }), nullptr);
        g_signal_connect(widget, "icon-press", G_CALLBACK(+[](GtkEntry *entry, GtkEntryIconPosition, GdkEvent *, gpointer) { change(id_of(entry), gtk_entry_get_text(entry)); }), nullptr);
        break;
    }
    set_id(widget, setting.id);
    if (AtkObject *spoken = gtk_widget_get_accessible(widget)) atk_object_set_name(spoken, setting.title.c_str());
    return widget;
}

GtkWidget *card()
{
    GtkWidget *list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_style_context_add_class(gtk_widget_get_style_context(list), "ns-card");
    return list;
}

GtkWidget *names(const std::string &title, const std::string &help)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(box), label(title, "ns-name"), FALSE, FALSE, 0);
    if (!help.empty()) gtk_box_pack_start(GTK_BOX(box), label(help, "dim-label"), FALSE, FALSE, 0);
    return box;
}

void add_row(GtkWidget *list, const std::string &title, const std::string &help, GtkWidget *widget, bool below = false)
{
    GtkWidget *row = gtk_list_box_row_new(), *box = gtk_box_new(below ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL, 14);
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
    gtk_style_context_add_class(gtk_widget_get_style_context(box), "ns-row");
    gtk_box_pack_start(GTK_BOX(box), names(title, help), !below, !below, 0);
    if (!below) gtk_widget_set_valign(widget, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(box), widget, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(row), box);
    gtk_container_add(GTK_CONTAINER(list), row);
}

bool installed(const std::string &program)
{
    char *found = g_find_program_in_path(program.c_str());
    g_free(found);
    return found != nullptr;
}

// The first command that this edition has.
const std::vector<std::string> *command_of(const Tool &tool)
{
    for (const auto &command : tool.commands) {
        const bool terminal = command[0].find("run-in-terminal") != std::string::npos;
        if (installed(command[0]) && (!terminal || installed(command.at(1)))) return &command;
    }
    return nullptr;
}

void add_tool(GtkWidget *list, const Tool &tool)
{
    GtkWidget *button = gtk_button_new_with_label("Ouvrir");
    g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        const auto *command = command_of(*static_cast<const Tool *>(data));
        if (!command) return;
        nexora::start(*command, "", [](int code, const std::string &, const std::string &err) {
            if (code == 127) say(err, GTK_MESSAGE_ERROR);
        });
    }), const_cast<Tool *>(&tool));
    add_row(list, tool.title, tool.help, button);
}

std::string first_match(const std::string &text, const std::string &key)
{
    for (const auto &line : nexora::lines(text))
        if (line.rfind(key, 0) == 0) return nexora::trim(line.substr(line.find_first_of(":=") + 1));
    return "";
}

std::string file(const char *path)
{
    char *text = nullptr;
    std::string result;
    if (g_file_get_contents(path, &text, nullptr, nullptr)) result = text;
    g_free(text);
    return result;
}

void about(GtkWidget *box)
{
    GtkWidget *list = card();
    std::string name = first_match(file("/etc/os-release"), "PRETTY_NAME");
    name.erase(std::remove(name.begin(), name.end(), '"'), name.end());
    const double memory = g_ascii_strtod(first_match(file("/proc/meminfo"), "MemTotal").c_str(), nullptr) / 1048576;
    std::error_code problem;
    const auto space = fs::space("/", problem);
    char text[160];
    const auto line = [&](const char *title, const std::string &value) { if (!value.empty()) add_row(list, title, "", label(value, "dim-label")); };
    line("Système", name);
    line("Noyau", nexora::trim(file("/proc/sys/kernel/osrelease")));
    line("Processeur", first_match(file("/proc/cpuinfo"), "model name"));
    g_snprintf(text, sizeof text, "%.1f Go", memory);
    line("Mémoire", text);
    if (!problem) {
        g_snprintf(text, sizeof text, "%.0f Go libres sur %.0f Go", static_cast<double>(space.available) / 1e9, static_cast<double>(space.capacity) / 1e9);
        line("Disque du système", text);
    }
    gtk_box_pack_start(GTK_BOX(box), list, FALSE, FALSE, 0);
}

std::string ask_file(const char *title, bool save)
{
    GtkWidget *dialog = gtk_file_chooser_dialog_new(title, GTK_WINDOW(app.window), save ? GTK_FILE_CHOOSER_ACTION_SAVE : GTK_FILE_CHOOSER_ACTION_OPEN, "Annuler", GTK_RESPONSE_CANCEL, save ? "Enregistrer" : "Ouvrir", GTK_RESPONSE_ACCEPT, nullptr);
    if (save) {
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dialog), TRUE);
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), "mes-reglages.nexora");
    }
    std::string result;
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        char *name = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
        if (name) result = name;
        g_free(name);
    }
    gtk_widget_destroy(dialog);
    return result;
}

void profile(const std::vector<std::string> &arguments)
{
    if (app.working) return;
    app.working = true;
    std::vector<std::string> command = {"/usr/bin/nexora-settings"};
    command.insert(command.end(), arguments.begin(), arguments.end());
    say("Un instant…", GTK_MESSAGE_OTHER);
    nexora::start(command, "", [](int code, const std::string &out, const std::string &err) {
        app.working = false;
        app.undo_id.clear();
        reload();
        say(code == 0 ? out : err, code == 0 ? GTK_MESSAGE_INFO : GTK_MESSAGE_ERROR);
        work();
    });
}

void profiles(GtkWidget *box)
{
    GtkWidget *list = card();
    const auto button = [&](const char *title, const char *help, const char *text, GCallback action) {
        GtkWidget *widget = gtk_button_new_with_label(text);
        g_signal_connect(widget, "clicked", action, nullptr);
        add_row(list, title, help, widget);
    };
    button("Enregistrer mes réglages", "Dans un fichier, pour un autre PC ou pour plus tard", "Enregistrer", G_CALLBACK(+[](GtkButton *, gpointer) {
        const auto name = ask_file("Enregistrer mes réglages", true);
        if (!name.empty()) profile({"export", name});
    }));
    button("Reprendre des réglages", "Depuis un fichier enregistré ici ou sur un autre PC", "Ouvrir", G_CALLBACK(+[](GtkButton *, gpointer) {
        const auto name = ask_file("Reprendre des réglages", false);
        if (!name.empty()) profile({"import", name});
    }));
    button("Tout remettre comme avant", "Annule tous les changements faits dans cette fenêtre", "Remettre", G_CALLBACK(+[](GtkButton *, gpointer) {
        GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(app.window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "Annuler tous tes changements ?");
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "Chaque réglage changé ici reprend sa valeur d'origine. La disposition des barres ne change pas.");
        gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Garder", GTK_RESPONSE_CANCEL, "Remettre", GTK_RESPONSE_OK, nullptr);
        const int answer = gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        if (answer == GTK_RESPONSE_OK) profile({"reset", "all"});
    }));
    gtk_box_pack_start(GTK_BOX(box), list, FALSE, FALSE, 0);
}

// "ecran" has to find "Écran".
std::string simple(const std::string &text)
{
    char *flat = g_str_to_ascii(text.c_str(), "C");
    const std::string result = nexora::lower(flat);
    g_free(flat);
    return result;
}

bool matches(const std::string &text, const std::vector<std::string> &wanted)
{
    const std::string all = simple(text);
    return std::all_of(wanted.begin(), wanted.end(), [&](const std::string &word) { return all.find(word) != std::string::npos; });
}

std::string page_title(const std::string &id)
{
    for (const auto &page : pages())
        if (page.id == id) return page.title;
    return "";
}

void show_page()
{
    app.filling = true;
    // The desktop has its own windows for these: always show what it has now.
    app.engine->forget_cache();
    if (GtkWidget *old = gtk_bin_get_child(GTK_BIN(app.scroll))) gtk_widget_destroy(old);
    app.page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(app.page), 24);

    const auto wanted = nexora::words(simple(gtk_entry_get_text(GTK_ENTRY(app.search))));
    const bool searching = !wanted.empty();
    gtk_box_pack_start(GTK_BOX(app.page), label(searching ? std::string("Résultats") : page_title(app.current), "ns-title"), FALSE, FALSE, 0);
    if (!searching && app.current == "system") about(app.page);
    if (!searching && app.current == "profile") profiles(app.page);

    GtkWidget *list = nullptr;
    std::string section;
    int shown = 0;
    for (const auto &setting : app.settings) {
        const std::string title = page_title(setting.page);
        if (searching ? !matches(setting.title + " " + setting.help + " " + setting.words + " " + setting.section + " " + title, wanted) : setting.page != app.current) continue;
        if (++shown > 40) break;
        const std::string head = searching ? title + " · " + setting.section : setting.section;
        if (!list || head != section) {
            list = card();
            gtk_box_pack_start(GTK_BOX(app.page), label(head, "ns-section"), FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(app.page), list, FALSE, FALSE, 0);
            section = head;
        }
        add_row(list, setting.title, setting.help, control(setting), setting.kind == Kind::picture);
    }
    list = nullptr;
    for (const auto &tool : tools()) {
        if (searching ? !matches(tool.title + " " + tool.help + " " + tool.words + " " + page_title(tool.page), wanted) : tool.page != app.current) continue;
        if (!command_of(tool)) continue;
        if (!list) {
            list = card();
            if (shown) gtk_box_pack_start(GTK_BOX(app.page), label("Aller plus loin", "ns-section"), FALSE, FALSE, 0);
            gtk_box_pack_start(GTK_BOX(app.page), list, FALSE, FALSE, 0);
        }
        add_tool(list, tool);
        shown++;
    }
    if (searching && !shown) gtk_box_pack_start(GTK_BOX(app.page), label("Rien trouvé. Essaie un autre mot, comme « son » ou « couleur ».", "dim-label"), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(app.scroll), app.page);
    gtk_widget_show_all(app.scroll);
    app.filling = false;
}

void go_to(const std::string &page)
{
    for (std::size_t i = 0; i < pages().size(); i++)
        if (page == pages()[i].id) gtk_list_box_select_row(GTK_LIST_BOX(app.side), gtk_list_box_get_row_at_index(GTK_LIST_BOX(app.side), static_cast<int>(i)));
}

void activate(GtkApplication *application, gpointer)
{
    if (app.window) return gtk_window_present(GTK_WINDOW(app.window));
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, style, -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);
    app.engine = std::make_unique<Engine>();
    app.settings = app.engine->available();

    app.window = gtk_application_window_new(application);
    gtk_window_set_default_size(GTK_WINDOW(app.window), 980, 700);
    gtk_window_set_icon_name(GTK_WINDOW(app.window), "org.nexora.settings");
    GtkWidget *header = gtk_header_bar_new();
    gtk_header_bar_set_title(GTK_HEADER_BAR(header), "Paramètres");
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header), TRUE);
    gtk_window_set_titlebar(GTK_WINDOW(app.window), header);

    GtkWidget *whole = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0), *left = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(left), "ns-side");
    app.search = gtk_search_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(app.search), "Chercher un réglage");
    g_object_set(app.search, "margin", 10, nullptr);
    gtk_box_pack_start(GTK_BOX(left), app.search, FALSE, FALSE, 0);
    app.side = gtk_list_box_new();
    for (const auto &page : pages()) {
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        gtk_box_pack_start(GTK_BOX(box), gtk_image_new_from_icon_name(page.icon.c_str(), GTK_ICON_SIZE_LARGE_TOOLBAR), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), label(page.title, nullptr), TRUE, TRUE, 0);
        gtk_container_add(GTK_CONTAINER(app.side), box);
    }
    GtkWidget *side = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(side), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(side), app.side);
    gtk_widget_set_size_request(left, 250, -1);
    gtk_box_pack_start(GTK_BOX(left), side, TRUE, TRUE, 0);

    app.bar = gtk_info_bar_new();
    app.message = label("", nullptr);
    gtk_container_add(GTK_CONTAINER(gtk_info_bar_get_content_area(GTK_INFO_BAR(app.bar))), app.message);
    app.undo = gtk_info_bar_add_button(GTK_INFO_BAR(app.bar), "Annuler", 1);
    gtk_info_bar_set_show_close_button(GTK_INFO_BAR(app.bar), TRUE);
    g_signal_connect(app.bar, "response", G_CALLBACK(+[](GtkInfoBar *bar, int answer, gpointer) {
        gtk_widget_hide(GTK_WIDGET(bar));
        if (answer != 1 || app.undo_id.empty()) return;
        const std::string id = app.undo_id;
        const std::string value = app.undo_value;
        change(id, value);
        // The control on the page still shows the value that was just undone.
        g_timeout_add(700, +[](gpointer) -> gboolean {
            if (app.working || !app.waiting.empty()) return G_SOURCE_CONTINUE;
            reload();
            return G_SOURCE_REMOVE;
        }, nullptr);
    }), nullptr);
    app.scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(app.scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_box_pack_start(GTK_BOX(right), app.bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right), app.scroll, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(whole), left, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(whole), right, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(app.window), whole);

    g_signal_connect(app.side, "row-selected", G_CALLBACK(+[](GtkListBox *, GtkListBoxRow *row, gpointer) {
        if (!row) return;
        app.current = pages()[static_cast<std::size_t>(gtk_list_box_row_get_index(row))].id;
        // This one shows the page too, but only when there was a search.
        if (*gtk_entry_get_text(GTK_ENTRY(app.search))) gtk_entry_set_text(GTK_ENTRY(app.search), "");
        else show_page();
    }), nullptr);
    g_signal_connect(app.search, "search-changed", G_CALLBACK(+[](GtkSearchEntry *, gpointer) { show_page(); }), nullptr);
    gtk_widget_show_all(app.window);
    gtk_widget_hide(app.bar);
    go_to(app.current);
}

}

int main(int argc, char **argv)
{
    g_set_prgname("nexora-settings-center");
    GtkApplication *application = gtk_application_new("org.nexora.settings", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate", G_CALLBACK(activate), nullptr);
    // "nexora-settings-center bar" opens that page, also in a window already there.
    GSimpleAction *open = g_simple_action_new("page", G_VARIANT_TYPE_STRING);
    g_signal_connect(open, "activate", G_CALLBACK(+[](GSimpleAction *, GVariant *page, gpointer) {
        app.current = g_variant_get_string(page, nullptr);
        if (app.window) go_to(app.current);
    }), nullptr);
    g_action_map_add_action(G_ACTION_MAP(application), G_ACTION(open));
    g_object_unref(open);
    if (argc == 2 && argv[1][0] != '-') {
        const std::string wanted = argv[1];
        if (std::any_of(pages().begin(), pages().end(), [&](const Page &page) { return page.id == wanted; }) && g_application_register(G_APPLICATION(application), nullptr, nullptr))
            g_action_group_activate_action(G_ACTION_GROUP(application), "page", g_variant_new_string(wanted.c_str()));
        argc = 1;
    }
    const int status = g_application_run(G_APPLICATION(application), argc, argv);
    app.engine.reset();
    g_object_unref(application);
    return status;
}
