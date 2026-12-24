#include "backup/plan.hpp"
#include "common/async.hpp"
#include "common/text.hpp"

#include <algorithm>
#include <ctime>
#include <functional>
#include <gtk/gtk.h>
#include <map>
#include <string>
#include <vector>

// The window of NEXORA Sauvegarde. Everything is done by the nexora-backup command:
// closing this window in the middle changes nothing for the files.

namespace {

using nexora::backup::size_text;
using nexora::backup::unescape;
using nexora::backup::when_text;

const char *const style =
    ".nx-card { border-radius: 14px; padding: 18px 22px; background: linear-gradient(135deg, #26343a, #172126); color: #f2f7f4; }"
    ".nx-card.good { background: linear-gradient(135deg, #1f8f63, #12634a); }"
    ".nx-card.late { background: linear-gradient(135deg, #b5741c, #7c4a0c); }"
    ".nx-title { font-size: 1.5em; font-weight: 700; }"
    ".nx-detail { opacity: .85; }"
    ".nx-section { font-weight: 700; margin-top: 4px; }"
    ".nx-list { border-radius: 10px; }"
    ".nx-list row { padding: 8px 10px; }";

enum Column { icon_column, name_column, size_column, date_column, folder_column, columns };

struct App {
    GtkWidget *window = nullptr, *bar = nullptr, *message = nullptr, *pages = nullptr, *back = nullptr;
    GtkWidget *card = nullptr, *title = nullptr, *detail = nullptr, *progress = nullptr, *go = nullptr;
    GtkWidget *drives = nullptr, *folders = nullptr, *more = nullptr, *automatic = nullptr, *find = nullptr, *verify = nullptr;
    GtkWidget *version = nullptr, *up = nullptr, *where = nullptr, *tree = nullptr, *put = nullptr, *working = nullptr;
    GtkListStore *entries = nullptr;
    nexora::backup::Settings settings;
    nexora::backup::Last last;
    std::string home, known, folder;
    bool here = false, updating = false, reading = false, looking = false;
    GSubprocess *run = nullptr; // the backup in progress
    std::vector<std::string> top; // the folders of the version on screen
};

App app;

void refresh();

void say(const std::string &text, GtkMessageType type = GTK_MESSAGE_ERROR)
{
    gtk_info_bar_set_message_type(GTK_INFO_BAR(app.bar), type);
    gtk_label_set_text(GTK_LABEL(app.message), nexora::trim(text).c_str());
    gtk_widget_set_visible(app.bar, !text.empty());
}

void command(std::vector<std::string> words, const std::string &input, nexora::Done done)
{
    words.insert(words.begin(), {"nexora-backup", "--plain"});
    nexora::start(words, input, std::move(done));
}

// For the small changes: says what went wrong, and shows the new state.
void change(std::vector<std::string> words)
{
    command(std::move(words), "", [](int code, const std::string &, const std::string &problem) {
        say(code == 0 ? "" : problem);
        refresh();
    });
}

GtkWidget *label(const std::string &text, const char *name)
{
    GtkWidget *widget = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(widget), 0);
    gtk_label_set_ellipsize(GTK_LABEL(widget), PANGO_ELLIPSIZE_MIDDLE);
    if (name) gtk_style_context_add_class(gtk_widget_get_style_context(widget), name);
    return widget;
}

GtkWidget *paragraph(const char *text, const char *name)
{
    GtkWidget *widget = label(text, name);
    gtk_label_set_ellipsize(GTK_LABEL(widget), PANGO_ELLIPSIZE_NONE);
    gtk_label_set_line_wrap(GTK_LABEL(widget), TRUE);
    return widget;
}

// A line of a list: a picture, two lines of text, and what can be done with it.
GtkWidget *row(GtkWidget *list, const char *icon, const std::string &title, const std::string &detail)
{
    GtkWidget *line = gtk_list_box_row_new(), *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_pack_start(GTK_BOX(box), gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_DND), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(names), label(title, nullptr), FALSE, FALSE, 0);
    if (!detail.empty()) gtk_box_pack_start(GTK_BOX(names), label(detail, "dim-label"), FALSE, FALSE, 0);
    gtk_widget_set_valign(names, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(box), names, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(line), box);
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(line), FALSE);
    gtk_container_add(GTK_CONTAINER(list), line);
    return box;
}

GtkWidget *button(GtkWidget *box, const char *text, const std::string &about, std::function<void()> action)
{
    GtkWidget *widget = gtk_button_new_with_label(text);
    gtk_widget_set_valign(widget, GTK_ALIGN_CENTER);
    // For a screen reader: "Retirer" alone does not say what.
    if (!about.empty()) atk_object_set_name(gtk_widget_get_accessible(widget), (std::string(text) + " " + about).c_str());
    g_signal_connect_data(widget, "clicked", G_CALLBACK(+[](GtkButton *, gpointer data) {
        // A copy: the action may rebuild the list, and this button with it.
        const auto act = *static_cast<std::function<void()> *>(data);
        act();
    }), new std::function<void()>(std::move(action)), +[](gpointer data, GClosure *) { delete static_cast<std::function<void()> *>(data); }, static_cast<GConnectFlags>(0));
    if (box) gtk_box_pack_end(GTK_BOX(box), widget, FALSE, FALSE, 0);
    return widget;
}

void empty(GtkWidget *list)
{
    gtk_container_foreach(GTK_CONTAINER(list), [](GtkWidget *child, gpointer) { gtk_widget_destroy(child); }, nullptr);
}

// --- Saving

void show_card()
{
    const long long now = std::time(nullptr);
    const bool chosen = !app.settings.uuid.empty(), late = chosen && now - app.last.when > 14 * 86400;
    GtkStyleContext *context = gtk_widget_get_style_context(app.card);
    for (const char *name : {"good", "late"}) gtk_style_context_remove_class(context, name);
    std::string title, detail;
    if (app.run) {
        title = "Sauvegarde en cours";
        detail = "Tu peux continuer à te servir du PC. Ne débranche pas le disque.";
        gtk_style_context_add_class(context, "good");
    } else if (!chosen) {
        title = "Aucune sauvegarde";
        detail = "Si le disque de ce PC tombe en panne, tes documents sont perdus. Branche un disque externe et choisis-le plus bas.";
    } else {
        title = !app.last.when ? "Prêt pour la première sauvegarde" : late ? "Ta sauvegarde est ancienne" : "Tes documents sont sauvegardés";
        detail = app.last.when ? "Dernière fois " + when_text(app.last.when, now) + " sur « " + app.settings.label + " » : " + std::to_string(app.last.files) + " fichiers, " + size_text(app.last.bytes) + "."
                               : "La première prend du temps. Les suivantes ne copient que ce qui a changé.";
        if (app.last.skipped) detail += " " + std::to_string(app.last.skipped) + " fichier(s) n'ont pas pu être lus.";
        if (!app.last.problem.empty()) detail += " La dernière tentative a échoué. " + app.last.problem;
        if (!app.here) detail += " Branche le disque pour en faire une autre.";
        gtk_style_context_add_class(context, late || !app.last.problem.empty() ? "late" : "good");
    }
    gtk_label_set_text(GTK_LABEL(app.title), title.c_str());
    gtk_label_set_text(GTK_LABEL(app.detail), detail.c_str());
    gtk_button_set_label(GTK_BUTTON(app.go), app.run ? "Arrêter" : "Sauvegarder maintenant");
    gtk_widget_set_visible(app.go, chosen || app.run);
    gtk_widget_set_sensitive(app.go, app.here || app.run);
    gtk_widget_set_visible(app.progress, app.run != nullptr);
    gtk_widget_set_visible(app.more, chosen);
    for (GtkWidget *widget : {app.find, app.verify}) gtk_widget_set_sensitive(widget, app.here && !app.run && !app.looking);
}

void save_now()
{
    if (app.run) {
        gtk_widget_set_sensitive(app.go, FALSE);
        g_subprocess_send_signal(app.run, 15);
        return;
    }
    say("");
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.progress), 0);
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(app.progress), "Je compte les fichiers…");
    app.run = nexora::follow({"nexora-backup", "--plain", "run"}, [](const std::string &line) {
        const auto parts = nexora::split(line, '\t');
        if (parts.size() < 6 || parts[0] != "progress") return;
        const double percent = std::strtod(parts[1].c_str(), nullptr);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.progress), percent / 100);
        gtk_progress_bar_set_text(GTK_PROGRESS_BAR(app.progress), (parts[1] + " %, " + size_text(std::atoll(parts[4].c_str())) + " sur " + size_text(std::atoll(parts[5].c_str()))).c_str());
    }, [](int code, const std::string &, const std::string &problem) {
        app.run = nullptr;
        if (code == 0) say("Sauvegarde terminée. Tu peux débrancher le disque : un virus ne peut rien contre un disque débranché.", GTK_MESSAGE_INFO);
        else say(problem, code == 6 ? GTK_MESSAGE_WARNING : GTK_MESSAGE_ERROR);
        refresh();
    });
    show_card();
}

// --- Choosing a drive

struct Choice {
    GtkWidget *dialog, *first, *second, *protect, *problem, *box;
    std::string uuid;
    std::vector<std::pair<GtkWidget *, std::string>> joins;
};

std::string joined(const Choice &choice)
{
    for (const auto &[radio, folder] : choice.joins) if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(radio))) return folder;
    return "";
}

void update_choice(Choice *choice)
{
    const bool old = !joined(*choice).empty(), secret = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(choice->protect));
    gtk_button_set_label(GTK_BUTTON(choice->protect), old ? "Elle a un mot de passe" : "Protéger par un mot de passe");
    gtk_widget_set_sensitive(choice->first, secret);
    // To open an old one, typing it once is enough: a mistake shows at once.
    gtk_widget_set_visible(choice->second, !old);
    gtk_widget_set_sensitive(choice->second, secret);
}

void prepare_drive(Choice *choice)
{
    const std::string join = joined(*choice), one = gtk_entry_get_text(GTK_ENTRY(choice->first)), two = gtk_entry_get_text(GTK_ENTRY(choice->second));
    const bool secret = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(choice->protect));
    const char *wrong = !secret ? "" : one.empty() ? "Écris un mot de passe, ou décoche la case." : join.empty() && one.size() < 8 ? "Il en faut un d'au moins 8 caractères." : join.empty() && one != two ? "Les deux ne sont pas pareils." : "";
    gtk_label_set_text(GTK_LABEL(choice->problem), wrong);
    if (*wrong) return;
    std::vector<std::string> words = {"setup", choice->uuid};
    if (!join.empty()) words.insert(words.end(), {"--join", join});
    gtk_widget_set_sensitive(choice->dialog, FALSE);
    command(words, (secret ? one : "") + "\n", [choice, join](int code, const std::string &, const std::string &problem) {
        gtk_widget_set_sensitive(choice->dialog, TRUE);
        if (code != 0) return gtk_label_set_text(GTK_LABEL(choice->problem), nexora::trim(problem).c_str());
        gtk_widget_destroy(choice->dialog);
        app.known.clear();
        app.here = true;
        refresh();
        // Somebody who opens an old backup wants its files back first.
        if (join.empty()) save_now();
    });
}

void choose(const std::string &uuid, const std::string &name)
{
    say("");
    command({"existing", uuid}, "", [uuid, name](int code, const std::string &out, const std::string &problem) {
        if (code != 0) return say(problem);
        auto *choice = new Choice;
        choice->uuid = uuid;
        choice->dialog = gtk_dialog_new_with_buttons(("Utiliser « " + name + " »").c_str(), GTK_WINDOW(app.window), static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT),
            "Annuler", GTK_RESPONSE_CANCEL, nullptr);
        gtk_style_context_add_class(gtk_widget_get_style_context(gtk_dialog_add_button(GTK_DIALOG(choice->dialog), "Utiliser ce disque", GTK_RESPONSE_OK)), "suggested-action");
        gtk_dialog_set_default_response(GTK_DIALOG(choice->dialog), GTK_RESPONSE_OK);
        choice->box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
        gtk_container_set_border_width(GTK_CONTAINER(choice->box), 18);
        const auto add = [&](GtkWidget *widget) { gtk_box_pack_start(GTK_BOX(choice->box), widget, FALSE, FALSE, 0); return widget; };
        add(paragraph("Rien n'est effacé sur ce disque : la sauvegarde va dans son propre dossier.", nullptr));

        const auto found = nexora::lines(out);
        if (!found.empty()) {
            GSList *group = nullptr;
            const auto radio = [&](const std::string &text) {
                GtkWidget *widget = add(gtk_radio_button_new_with_label(group, text.c_str()));
                group = gtk_radio_button_get_group(GTK_RADIO_BUTTON(widget));
                g_signal_connect(widget, "toggled", G_CALLBACK(+[](GtkToggleButton *, gpointer data) { update_choice(static_cast<Choice *>(data)); }), choice);
                return widget;
            };
            for (const auto &line : found) {
                const std::string folder = unescape(line);
                choice->joins.emplace_back(radio("Continuer la sauvegarde « " + folder.substr(folder.find('/') + 1) + " »"), folder);
            }
            radio("En commencer une autre");
        }
        choice->protect = add(gtk_check_button_new_with_label("Protéger par un mot de passe"));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(choice->protect), TRUE);
        g_signal_connect(choice->protect, "toggled", G_CALLBACK(+[](GtkToggleButton *, gpointer data) { update_choice(static_cast<Choice *>(data)); }), choice);
        const auto entry = [&](const char *text) {
            GtkWidget *widget = add(gtk_entry_new());
            gtk_entry_set_visibility(GTK_ENTRY(widget), FALSE);
            gtk_entry_set_placeholder_text(GTK_ENTRY(widget), text);
            gtk_entry_set_activates_default(GTK_ENTRY(widget), TRUE);
            atk_object_set_name(gtk_widget_get_accessible(widget), text);
            return widget;
        };
        choice->first = entry("Mot de passe");
        choice->second = entry("Le même encore une fois");
        add(paragraph("Avec lui, celui qui trouve le disque ne peut rien lire. Mais si tu l'oublies, personne ne peut t'aider : écris-le sur un papier, ailleurs que dans ce PC.", "dim-label"));
        choice->problem = add(paragraph("", "error"));
        gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(choice->dialog))), choice->box);
        gtk_window_set_default_size(GTK_WINDOW(choice->dialog), 460, -1);
        gtk_window_set_resizable(GTK_WINDOW(choice->dialog), FALSE);
        g_signal_connect(choice->dialog, "response", G_CALLBACK(+[](GtkDialog *dialog, int answer, gpointer data) {
            if (answer == GTK_RESPONSE_OK) prepare_drive(static_cast<Choice *>(data));
            else gtk_widget_destroy(GTK_WIDGET(dialog));
        }), choice);
        g_signal_connect(choice->dialog, "destroy", G_CALLBACK(+[](GtkWidget *, gpointer data) { delete static_cast<Choice *>(data); }), choice);
        gtk_widget_show_all(choice->dialog);
        update_choice(choice);
    });
}

void stop_using()
{
    GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(app.window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "Ne plus utiliser « %s » ?", app.settings.label.c_str());
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", "Les versions déjà enregistrées restent sur le disque. Tu pourras les rouvrir avec le même mot de passe.");
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Annuler", GTK_RESPONSE_CANCEL, "Ne plus l'utiliser", GTK_RESPONSE_OK, nullptr);
    const int answer = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    if (answer == GTK_RESPONSE_OK) change({"forget"});
}

// --- The folders

std::string short_name(const std::string &path)
{
    if (path == app.home) return "Tout mon dossier personnel";
    return path.rfind(app.home + "/", 0) == 0 ? path.substr(app.home.size() + 1) : path;
}

void pick(const char *title, const char *action)
{
    GtkFileChooserNative *dialog = gtk_file_chooser_native_new(title, GTK_WINDOW(app.window), GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, "Choisir", "Annuler");
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), app.home.c_str());
    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        if (char *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog))) {
            change({"folder", action, path});
            g_free(path);
        }
    }
    g_object_unref(dialog);
}

// --- Finding files again

void show_folder(const std::string &folder);

std::string version_id()
{
    const char *id = gtk_combo_box_get_active_id(GTK_COMBO_BOX(app.version));
    return id ? id : "";
}

void add_entry(const char *icon, const std::string &name, const std::string &size, const std::string &date, bool folder)
{
    GtkTreeIter place;
    char *shown = g_utf8_make_valid(name.c_str(), -1);
    gtk_list_store_insert_with_values(app.entries, &place, -1, icon_column, icon, name_column, shown, size_column, size.c_str(), date_column, date.c_str(), folder_column, folder, -1);
    g_free(shown);
}

void show_folder(const std::string &folder)
{
    app.folder = folder;
    gtk_list_store_clear(app.entries);
    gtk_widget_set_sensitive(app.up, !folder.empty());
    gtk_label_set_text(GTK_LABEL(app.where), folder.empty() ? "Cette version" : folder.c_str());
    // The folders that were saved, when there are several of them.
    if (folder.empty()) {
        for (const auto &path : app.top) add_entry("folder", path, "", "", true);
        return;
    }
    gtk_spinner_start(GTK_SPINNER(app.working));
    const std::string id = version_id();
    command({"files", id, folder}, "", [folder, id](int code, const std::string &out, const std::string &problem) {
        if (app.folder != folder || version_id() != id) return;
        gtk_spinner_stop(GTK_SPINNER(app.working));
        if (code != 0) return say(problem);
        for (const auto &line : nexora::lines(out)) {
            // The name comes last: it is the only one that can hold anything.
            const auto a = line.find('\t'), b = line.find('\t', a + 1), c = line.find('\t', b + 1);
            if (a == std::string::npos || b == std::string::npos || c == std::string::npos) continue;
            const bool inside = line[0] == 'd';
            const std::time_t when = static_cast<std::time_t>(std::atoll(line.substr(b + 1, c - b - 1).c_str()));
            char date[32] = "";
            if (when > 0) std::strftime(date, sizeof date, "%d/%m/%Y %H:%M", std::localtime(&when));
            add_entry(inside ? "folder" : "text-x-generic", unescape(line.substr(c + 1)), inside ? "" : size_text(std::atoll(line.substr(a + 1, b - a - 1).c_str())), date, inside);
        }
    });
}

void open_versions()
{
    say("");
    app.looking = true;
    show_card();
    command({"versions"}, "", [](int code, const std::string &out, const std::string &problem) {
        app.looking = false;
        show_card();
        if (code != 0) return say(problem);
        const auto list = nexora::lines(out);
        if (list.empty()) return say("Il n'y a pas encore de version : fais d'abord une sauvegarde.", GTK_MESSAGE_INFO);
        app.updating = true;
        gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(app.version));
        for (const auto &line : list) {
            const auto parts = nexora::split(line, '\t');
            if (parts.size() < 3) continue;
            const std::time_t when = static_cast<std::time_t>(std::atoll(parts[1].c_str()));
            char date[48];
            std::strftime(date, sizeof date, "%d/%m/%Y à %H:%M", std::localtime(&when));
            gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(app.version), parts[0].c_str(), date);
            std::string folders;
            for (std::size_t i = 3; i < parts.size(); i++) folders += parts[i] + "\t";
            g_object_set_data_full(G_OBJECT(app.version), parts[0].c_str(), g_strdup(folders.c_str()), g_free);
        }
        app.updating = false;
        gtk_stack_set_visible_child_name(GTK_STACK(app.pages), "versions");
        gtk_widget_show(app.back);
        gtk_combo_box_set_active(GTK_COMBO_BOX(app.version), 0);
    });
}

void change_version(GtkComboBox *, gpointer)
{
    const std::string id = version_id();
    if (app.updating || id.empty()) return;
    app.top.clear();
    if (const auto *folders = static_cast<const char *>(g_object_get_data(G_OBJECT(app.version), id.c_str())))
        for (const auto &folder : nexora::split(folders, '\t')) app.top.push_back(unescape(folder));
    show_folder(app.top.size() == 1 ? app.top.front() : "");
}

std::string below(const std::string &name) { return app.folder.empty() ? name : app.folder == "/" ? "/" + name : app.folder + "/" + name; }

void put_back(const std::string &path)
{
    if (path.empty() || app.looking) return;
    say("");
    app.looking = true;
    gtk_widget_set_sensitive(app.put, FALSE);
    gtk_spinner_start(GTK_SPINNER(app.working));
    command({"restore", version_id(), path}, "", [](int code, const std::string &out, const std::string &problem) {
        app.looking = false;
        gtk_widget_set_sensitive(app.put, TRUE);
        gtk_spinner_stop(GTK_SPINNER(app.working));
        if (code != 0) return say(problem);
        std::string where;
        for (const auto &line : nexora::lines(out)) if (line.rfind("done\t", 0) == 0) where = unescape(line.substr(5));
        say("Remis dans « " + short_name(where) + " ». Rien n'a été remplacé.", GTK_MESSAGE_INFO);
        char *address = g_filename_to_uri(where.c_str(), nullptr, nullptr);
        if (address) gtk_show_uri_on_window(GTK_WINDOW(app.window), address, GDK_CURRENT_TIME, nullptr);
        g_free(address);
    });
}

bool selected(std::string &name, bool &folder)
{
    GtkTreeIter place;
    GtkTreeModel *model = nullptr;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(app.tree)), &model, &place)) return false;
    char *text = nullptr;
    gboolean inside = FALSE;
    gtk_tree_model_get(model, &place, name_column, &text, folder_column, &inside, -1);
    name = text ? text : "";
    folder = inside;
    g_free(text);
    return true;
}

void open_entry(GtkTreeView *view, GtkTreePath *path, GtkTreeViewColumn *, gpointer)
{
    gtk_tree_selection_select_path(gtk_tree_view_get_selection(view), path);
    std::string name;
    bool folder = false;
    if (!selected(name, folder)) return;
    folder ? show_folder(below(name)) : put_back(below(name));
}

void check_backup()
{
    say("Je relis la sauvegarde. Cela peut prendre quelques minutes.", GTK_MESSAGE_INFO);
    app.looking = true;
    show_card();
    command({"check"}, "", [](int code, const std::string &, const std::string &problem) {
        app.looking = false;
        show_card();
        code == 0 ? say("La sauvegarde est en bon état.", GTK_MESSAGE_INFO) : say(problem);
    });
}

// --- The state

void show_state(const std::string &state, const std::string &drives)
{
    auto values = nexora::pairs(state);
    app.settings = nexora::backup::read_settings(state);
    app.last = nexora::backup::read_last(state);
    app.home = unescape(values["home"]);
    app.here = values["here"] == "1";
    show_card();
    app.updating = true;
    gtk_switch_set_active(GTK_SWITCH(app.automatic), app.settings.automatic);
    app.updating = false;
    // Lists that are built again move under the mouse: only when something changed.
    if (state + drives == app.known) return;
    app.known = state + drives;

    empty(app.drives);
    bool listed = false;
    for (const auto &line : nexora::lines(drives)) {
        const auto parts = nexora::split(line, '\t');
        if (parts.size() < 6) continue;
        const std::string uuid = parts[0], name = unescape(parts[1]);
        const long long free = std::atoll(parts[3].c_str());
        const bool outside = parts[4] == "1", used = uuid == app.settings.uuid;
        listed = listed || used;
        GtkWidget *box = row(app.drives, outside ? "drive-removable-media" : "drive-harddisk", name, size_text(std::atoll(parts[2].c_str())) + (free >= 0 ? ", " + size_text(free) + " libres" : "") + (outside ? "" : ", dans le PC"));
        if (used) button(box, "Ne plus l'utiliser", "", stop_using);
        else button(box, "Utiliser…", name, [uuid, name] { choose(uuid, name); });
    }
    if (!app.settings.uuid.empty() && !listed) button(row(app.drives, "drive-harddisk", app.settings.label, "Pas branché"), "Ne plus l'utiliser", "", stop_using);
    gtk_widget_show_all(app.drives);

    empty(app.folders);
    for (const auto &path : app.settings.keep) {
        GtkWidget *box = row(app.folders, "folder", short_name(path), "");
        if (app.settings.keep.size() > 1) button(box, "Retirer", short_name(path), [path] { change({"folder", "remove", path}); });
    }
    for (const auto &path : app.settings.leave)
        button(row(app.folders, "folder", short_name(path), "Laissé de côté"), "Retirer", short_name(path), [path] { change({"folder", "unignore", path}); });
    gtk_widget_show_all(app.folders);
}

void refresh()
{
    if (app.reading) return;
    app.reading = true;
    command({"status"}, "", [](int code, const std::string &state, const std::string &problem) {
        if (code != 0) {
            app.reading = false;
            return say(problem);
        }
        command({"drives"}, "", [state](int, const std::string &drives, const std::string &) {
            app.reading = false;
            show_state(state, drives);
        });
    });
}

// --- The window

GtkWidget *list(const char *nothing)
{
    GtkWidget *box = gtk_list_box_new(), *text = paragraph(nothing, "dim-label");
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(box), GTK_SELECTION_NONE);
    gtk_style_context_add_class(gtk_widget_get_style_context(box), "nx-list");
    gtk_style_context_add_class(gtk_widget_get_style_context(box), "frame");
    g_object_set(text, "margin", 14, nullptr);
    gtk_widget_show(text);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(box), text);
    return box;
}

GtkWidget *line_of(std::initializer_list<GtkWidget *> widgets)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    for (GtkWidget *widget : widgets) gtk_box_pack_start(GTK_BOX(box), widget, FALSE, FALSE, 0);
    return box;
}

GtkWidget *build_home()
{
    GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr), *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_set_border_width(GTK_CONTAINER(page), 18);
    app.card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_style_context_add_class(gtk_widget_get_style_context(app.card), "nx-card");
    app.title = label("", "nx-title");
    app.detail = paragraph("", "nx-detail");
    app.progress = gtk_progress_bar_new();
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(app.progress), TRUE);
    app.go = button(nullptr, "Sauvegarder maintenant", "", save_now);
    gtk_widget_set_halign(app.go, GTK_ALIGN_START);
    for (GtkWidget *widget : {app.title, app.detail, app.progress, app.go}) gtk_box_pack_start(GTK_BOX(app.card), widget, FALSE, FALSE, 0);

    app.drives = list("Aucun disque externe. Branche un disque dur ou une clé USB assez grande : il apparaît ici tout seul.");
    app.more = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    app.folders = list("");
    app.automatic = gtk_switch_new();
    gtk_widget_set_valign(app.automatic, GTK_ALIGN_CENTER);
    atk_object_set_name(gtk_widget_get_accessible(app.automatic), "Sauvegarder dès que le disque est branché");
    g_signal_connect(app.automatic, "state-set", G_CALLBACK(+[](GtkSwitch *, gboolean on, gpointer) -> gboolean {
        if (!app.updating) change({"auto", on ? "on" : "off"});
        return FALSE;
    }), nullptr);
    GtkWidget *always = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_pack_start(GTK_BOX(names), label("Sauvegarder dès que le disque est branché", nullptr), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(names), paragraph("Un message dit quand c'est fini. Rien ne tourne le reste du temps.", "dim-label"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(always), names, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(always), app.automatic, FALSE, FALSE, 0);
    app.find = button(nullptr, "Retrouver des fichiers…", "", open_versions);
    app.verify = button(nullptr, "Vérifier la sauvegarde", "", check_backup);
    for (GtkWidget *widget : {label("Ce qui est gardé", "nx-section"), app.folders,
             line_of({button(nullptr, "Ajouter un dossier…", "", [] { pick("Garder aussi ce dossier", "add"); }), button(nullptr, "Laisser un dossier de côté…", "", [] { pick("Ne pas garder ce dossier", "ignore"); })}),
             always, line_of({app.find, app.verify})})
        gtk_box_pack_start(GTK_BOX(app.more), widget, FALSE, FALSE, 0);
    for (GtkWidget *widget : {app.card, label("Disque", "nx-section"), app.drives, app.more}) gtk_box_pack_start(GTK_BOX(page), widget, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(scroll), page);
    return scroll;
}

GtkWidget *build_versions()
{
    GtkWidget *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(page), 18);
    app.version = gtk_combo_box_text_new();
    atk_object_set_name(gtk_widget_get_accessible(app.version), "Version");
    g_signal_connect(app.version, "changed", G_CALLBACK(change_version), nullptr);
    app.up = gtk_button_new_from_icon_name("go-up-symbolic", GTK_ICON_SIZE_BUTTON);
    atk_object_set_name(gtk_widget_get_accessible(app.up), "Dossier au-dessus");
    g_signal_connect(app.up, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) {
        if (std::find(app.top.begin(), app.top.end(), app.folder) != app.top.end()) return show_folder(app.top.size() > 1 ? "" : app.folder);
        const auto at = app.folder.find_last_of('/');
        show_folder(at == 0 || at == std::string::npos ? "/" : app.folder.substr(0, at));
    }), nullptr);
    app.where = label("", nullptr);
    app.working = gtk_spinner_new();
    GtkWidget *way = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(way), app.up, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(way), app.where, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(way), app.working, FALSE, FALSE, 0);

    app.entries = gtk_list_store_new(columns, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_BOOLEAN);
    app.tree = gtk_tree_view_new_with_model(GTK_TREE_MODEL(app.entries));
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(app.tree), name_column);
    GtkTreeViewColumn *name = gtk_tree_view_column_new();
    gtk_tree_view_column_set_title(name, "Nom");
    gtk_tree_view_column_set_expand(name, TRUE);
    GtkCellRenderer *icon = gtk_cell_renderer_pixbuf_new(), *text = gtk_cell_renderer_text_new();
    g_object_set(text, "ellipsize", PANGO_ELLIPSIZE_MIDDLE, nullptr);
    gtk_tree_view_column_pack_start(name, icon, FALSE);
    gtk_tree_view_column_add_attribute(name, icon, "icon-name", icon_column);
    gtk_tree_view_column_pack_start(name, text, TRUE);
    gtk_tree_view_column_add_attribute(name, text, "text", name_column);
    gtk_tree_view_append_column(GTK_TREE_VIEW(app.tree), name);
    gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(app.tree), -1, "Taille", gtk_cell_renderer_text_new(), "text", size_column, nullptr);
    gtk_tree_view_insert_column_with_attributes(GTK_TREE_VIEW(app.tree), -1, "Modifié", gtk_cell_renderer_text_new(), "text", date_column, nullptr);
    g_signal_connect(app.tree, "row-activated", G_CALLBACK(open_entry), nullptr);
    GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(scroll), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(scroll), app.tree);

    app.put = button(nullptr, "Remettre la sélection", "", [] {
        std::string name;
        bool folder = false;
        if (selected(name, folder)) put_back(below(name));
        else if (!app.folder.empty()) put_back(app.folder);
        else say("Choisis d'abord un fichier ou un dossier dans la liste.", GTK_MESSAGE_INFO);
    });
    gtk_style_context_add_class(gtk_widget_get_style_context(app.put), "suggested-action");
    gtk_widget_set_halign(app.put, GTK_ALIGN_END);
    gtk_box_pack_start(GTK_BOX(page), line_of({label("Version du", nullptr), app.version}), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), way, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), scroll, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(page), paragraph("Les fichiers sont remis dans un nouveau dossier de ton dossier personnel. Rien de ce que tu as maintenant n'est remplacé. Sans sélection, tout le dossier affiché est remis.", "dim-label"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), app.put, FALSE, FALSE, 0);
    return page;
}

gboolean closing(GtkWidget *, GdkEvent *, gpointer)
{
    if (!app.run) return FALSE;
    GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(app.window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "Une sauvegarde est en cours");
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", "Si tu l'arrêtes, les versions déjà faites restent intactes.");
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Arrêter et fermer", GTK_RESPONSE_CLOSE, "Continuer", GTK_RESPONSE_CANCEL, nullptr);
    const int answer = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    if (answer != GTK_RESPONSE_CLOSE) return TRUE;
    if (app.run) g_subprocess_send_signal(app.run, 15);
    return FALSE;
}

void activate(GtkApplication *application, gpointer)
{
    if (app.window) return gtk_window_present(GTK_WINDOW(app.window));
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, style, -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);

    app.window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(app.window), "Sauvegarde");
    gtk_window_set_default_size(GTK_WINDOW(app.window), 620, 680);
    gtk_window_set_icon_name(GTK_WINDOW(app.window), "org.nexora.backup");
    GtkWidget *header = gtk_header_bar_new();
    gtk_header_bar_set_title(GTK_HEADER_BAR(header), "Sauvegarde");
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header), TRUE);
    app.back = gtk_button_new_from_icon_name("go-previous-symbolic", GTK_ICON_SIZE_BUTTON);
    atk_object_set_name(gtk_widget_get_accessible(app.back), "Retour");
    g_signal_connect(app.back, "clicked", G_CALLBACK(+[](GtkButton *self, gpointer) {
        gtk_stack_set_visible_child_name(GTK_STACK(app.pages), "home");
        gtk_widget_hide(GTK_WIDGET(self));
        say("");
    }), nullptr);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), app.back);
    gtk_window_set_titlebar(GTK_WINDOW(app.window), header);

    app.bar = gtk_info_bar_new();
    app.message = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(app.message), TRUE);
    gtk_label_set_xalign(GTK_LABEL(app.message), 0);
    gtk_container_add(GTK_CONTAINER(gtk_info_bar_get_content_area(GTK_INFO_BAR(app.bar))), app.message);
    gtk_info_bar_set_show_close_button(GTK_INFO_BAR(app.bar), TRUE);
    g_signal_connect(app.bar, "response", G_CALLBACK(+[](GtkInfoBar *bar, int, gpointer) { gtk_widget_hide(GTK_WIDGET(bar)); }), nullptr);
    app.pages = gtk_stack_new();
    gtk_stack_add_named(GTK_STACK(app.pages), build_home(), "home");
    gtk_stack_add_named(GTK_STACK(app.pages), build_versions(), "versions");
    GtkWidget *all = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start(GTK_BOX(all), app.bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(all), app.pages, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(app.window), all);
    g_signal_connect(app.window, "delete-event", G_CALLBACK(closing), nullptr);
    gtk_widget_show_all(app.window);
    for (GtkWidget *widget : {app.bar, app.back, app.progress, app.more, app.go}) gtk_widget_hide(widget);
    refresh();
    // A drive that arrives or leaves shows by itself.
    g_timeout_add_seconds(3, +[](gpointer) -> gboolean { if (!app.run) refresh(); return G_SOURCE_CONTINUE; }, nullptr);
}

}

int main(int argc, char **argv)
{
    g_set_prgname("nexora-backup-center");
    GtkApplication *application = gtk_application_new("org.nexora.backup", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate", G_CALLBACK(activate), nullptr);
    const int status = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return status;
}
