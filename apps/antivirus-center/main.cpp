#include "common/async.hpp"
#include "common/text.hpp"

#include <csignal>
#include <cstdlib>
#include <functional>
#include <gtk/gtk.h>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

namespace {

using nexora::start;

const char *const program = "/usr/bin/nexora-antivirus";
const char *const shield = "/usr/bin/nexora-shield";
// The larger window of Standard and Full. This one stays for Lite: it needs ten
// times less memory.
const char *const larger = "/usr/bin/nexora-antivirus-app";

const char *const style =
    ".nx-card { border-radius: 14px; padding: 22px; background: linear-gradient(135deg, #26343a, #172126); color: #f2f7f4; }"
    ".nx-card.good { background: linear-gradient(135deg, #1f8f63, #12634a); }"
    ".nx-card.warning { background: linear-gradient(135deg, #b9772a, #7f4c17); }"
    ".nx-card.danger { background: linear-gradient(135deg, #b23b3b, #6f1f26); }"
    ".nx-title { font-size: 1.5em; font-weight: 700; }"
    ".nx-detail { opacity: .85; }"
    ".nx-section { font-weight: 700; margin-top: 4px; }"
    ".nx-list { border-radius: 10px; }"
    ".nx-list row { padding: 8px 10px; }"
    ".nx-main { padding: 8px 26px; font-weight: 700; border-radius: 20px; }"
    ".nx-card progress, .nx-card trough { min-height: 8px; border-radius: 4px; }";

struct App {
    GtkWidget *window = nullptr, *card = nullptr, *title = nullptr, *detail = nullptr, *main = nullptr, *stop = nullptr, *bar = nullptr;
    GtkWidget *choices = nullptr, *found = nullptr, *found_title = nullptr, *all = nullptr, *kept = nullptr, *history = nullptr;
    GtkWidget *guard = nullptr, *daily = nullptr, *guard_help = nullptr, *watch = nullptr, *watch_help = nullptr, *paused = nullptr, *paused_title = nullptr, *info = nullptr, *message = nullptr, *settings = nullptr;
    GSubprocess *scan = nullptr;
    gint64 began = 0;
    unsigned long files = 0, skipped = 0;
    int suspects = 0, strange = 0, moved = 0, ignored = 0;
    bool busy = false, updating = false, stopped = false, finished = false;
    std::string action;
    std::vector<std::string> asked;
};

App app;

void refresh();

GtkWidget *label(const std::string &text, const char *name, bool wrap = false)
{
    GtkWidget *widget = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(widget), 0);
    if (wrap) {
        gtk_label_set_line_wrap(GTK_LABEL(widget), TRUE);
        gtk_label_set_line_wrap_mode(GTK_LABEL(widget), PANGO_WRAP_WORD_CHAR);
    } else gtk_label_set_ellipsize(GTK_LABEL(widget), PANGO_ELLIPSIZE_MIDDLE);
    if (name) gtk_style_context_add_class(gtk_widget_get_style_context(widget), name);
    return widget;
}

void say(const std::string &text, GtkMessageType type)
{
    gtk_info_bar_set_message_type(GTK_INFO_BAR(app.info), type);
    gtk_label_set_text(GTK_LABEL(app.message), nexora::trim(text).c_str());
    gtk_widget_set_visible(app.info, !text.empty());
}

void set_busy(bool busy)
{
    app.busy = busy;
    for (GtkWidget *widget : {app.main, app.choices, app.settings, app.found, app.all, app.kept}) gtk_widget_set_sensitive(widget, !busy);
}

void paint(const char *look, const std::string &title, const std::string &detail)
{
    GtkStyleContext *context = gtk_widget_get_style_context(app.card);
    for (const char *name : {"good", "warning", "danger"}) gtk_style_context_remove_class(context, name);
    if (look) gtk_style_context_add_class(context, look);
    gtk_label_set_text(GTK_LABEL(app.title), title.c_str());
    gtk_label_set_text(GTK_LABEL(app.detail), detail.c_str());
}

std::string plural(unsigned long count, const char *one, const char *many) { return std::to_string(count) + " " + (count > 1 ? many : one); }

unsigned long number(const std::string &text) { return std::strtoul(text.c_str(), nullptr, 10); }

// "file:///home/..." to something that can be read.
std::string readable(const std::string &uri)
{
    char *path = g_filename_from_uri(uri.c_str(), nullptr, nullptr), *text = path ? g_filename_display_name(path) : nullptr;
    const std::string result = text ? text : uri;
    g_free(text);
    g_free(path);
    return result;
}

std::string last_part(const std::string &path)
{
    char *name = g_path_get_basename(path.c_str());
    const std::string result = name;
    g_free(name);
    return result;
}

std::string date(const std::string &seconds)
{
    GDateTime *moment = g_date_time_new_from_unix_local(g_ascii_strtoll(seconds.c_str(), nullptr, 10));
    char *text = moment ? g_date_time_format(moment, "%d/%m/%Y à %H:%M") : nullptr;
    const std::string result = text ? text : "?";
    g_free(text);
    if (moment) g_date_time_unref(moment);
    return result;
}

// The window has no rights and no logic of its own: all goes through
// nexora-antivirus, in the background, so that it never freezes.
void act(std::vector<std::string> command, bool administrator, const std::function<void(bool)> &then = {})
{
    if (app.busy) return;
    if (command[0] != shield) command.insert(command.begin(), program);
    if (administrator) command.insert(command.begin(), "pkexec");
    say("", GTK_MESSAGE_INFO);
    set_busy(true);
    start(command, "", [administrator, then](int code, const std::string &out, const std::string &err) {
        set_busy(false);
        // pkexec gives 126 or 127 when the password dialog is closed.
        if (administrator && (code == 126 || code == 127)) say("Action annulée : l'identification n'a pas été faite.", GTK_MESSAGE_WARNING);
        else say(code == 0 ? out : err.empty() ? "L'action a échoué." : err, code == 0 ? GTK_MESSAGE_INFO : GTK_MESSAGE_ERROR);
        if (then) then(code == 0);
        refresh();
    });
}

bool confirm(const std::string &question, const char *detail, const char *action)
{
    GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(app.window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", question.c_str());
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", detail);
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Annuler", GTK_RESPONSE_CANCEL, action, GTK_RESPONSE_OK, nullptr);
    const int answer = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    return answer == GTK_RESPONSE_OK;
}

struct Item {
    std::string key, name, title;
    GtkWidget *row;
};

void clear(GtkWidget *list)
{
    gtk_container_foreach(GTK_CONTAINER(list), [](GtkWidget *child, gpointer) { gtk_widget_destroy(child); }, nullptr);
}

GtkWidget *add_row(GtkWidget *list, const char *icon, const std::string &title, const std::string &detail, const std::vector<std::pair<const char *, GCallback>> &buttons, const Item &item)
{
    GtkWidget *row = gtk_list_box_row_new(), *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(row), FALSE);
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
    gtk_box_pack_start(GTK_BOX(box), gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_LARGE_TOOLBAR), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(names), label(title, nullptr), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(names), label(detail, "dim-label", true), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), names, TRUE, TRUE, 0);
    for (auto button = buttons.rbegin(); button != buttons.rend(); ++button) {
        GtkWidget *widget = gtk_button_new_with_label(button->first);
        gtk_widget_set_valign(widget, GTK_ALIGN_CENTER);
        g_signal_connect_data(widget, "clicked", button->second, new Item {item.key, item.name, item.title, row}, +[](gpointer data, GClosure *) { delete static_cast<Item *>(data); }, G_CONNECT_DEFAULT);
        gtk_box_pack_end(GTK_BOX(box), widget, FALSE, FALSE, 0);
    }
    gtk_container_add(GTK_CONTAINER(row), box);
    g_object_set_data_full(G_OBJECT(row), "item", new Item {item.key, item.name, item.title, row}, +[](gpointer data) { delete static_cast<Item *>(data); });
    gtk_container_add(GTK_CONTAINER(list), row);
    gtk_widget_show_all(row);
    return row;
}

void show_result()
{
    const std::string read = plural(app.files, "fichier lu", "fichiers lus") + (app.skipped ? ", " + plural(app.skipped, "non lisible", "non lisibles") : "");
    if (app.suspects) paint("danger", plural(static_cast<unsigned long>(app.suspects), "fichier suspect", "fichiers suspects"), read + ". N'ouvre pas ces fichiers. Rien n'est supprimé sans ton accord.");
    else if (app.strange) paint("warning", "Aucun virus connu, mais regarde la liste", read + ". Un programme lancé tout seul est inhabituel.");
    // Saying "no virus found" after some were put aside would be wrong.
    else if (app.moved) paint("good", plural(static_cast<unsigned long>(app.moved), "fichier mis en quarantaine", "fichiers mis en quarantaine"), "Pour les remettre ou les supprimer, ouvre l'onglet Quarantaine.");
    else if (app.ignored) paint("good", "Aucun autre fichier suspect", read + ". Ceux que tu ignores ne seront plus signalés.");
    else paint("good", "Aucun virus connu trouvé", read + ". Un virus tout récent peut échapper à l'analyse.");
    gtk_widget_set_visible(app.found_title, app.suspects + app.strange > 0);
    gtk_widget_set_visible(app.found, app.suspects + app.strange > 0);
    gtk_widget_set_visible(app.all, app.suspects > 1);
}

// A row leaves the list once its file is dealt with.
void settled(GtkWidget *row, int &counter)
{
    gtk_widget_destroy(row);
    app.suspects--;
    counter++;
    show_result();
}

void keep_file(GtkButton *, gpointer data)
{
    const Item item = *static_cast<Item *>(data);
    act({"keep", "--name", item.name, item.key}, false, [item](bool good) { if (good) settled(item.row, app.moved); });
}

void ignore_file(GtkButton *, gpointer data)
{
    const Item item = *static_cast<Item *>(data);
    if (!confirm("Ne plus signaler « " + item.title + " » ?", "Fais-le seulement si tu sais d'où vient ce fichier. Il restera à sa place.", "Ne plus signaler")) return;
    act({"ignore", item.key}, false, [item](bool good) { if (good) settled(item.row, app.ignored); });
}

// One after the other: each answer starts the next one.
void keep_next()
{
    GList *rows = gtk_container_get_children(GTK_CONTAINER(app.found));
    const Item *next = nullptr;
    for (GList *row = rows; row && !next; row = row->next) {
        const auto *item = static_cast<Item *>(g_object_get_data(G_OBJECT(row->data), "item"));
        if (item && !item->name.empty()) next = item;
    }
    g_list_free(rows);
    if (!next) return;
    const Item item = *next;
    act({"keep", "--name", item.name, item.key}, false, [item](bool good) {
        if (!good) return;
        settled(item.row, app.moved);
        if (app.suspects > 0) g_idle_add(+[](gpointer) -> gboolean { keep_next(); return G_SOURCE_REMOVE; }, nullptr);
    });
}

void restore_file(GtkButton *, gpointer data)
{
    const Item item = *static_cast<Item *>(data);
    if (confirm("Remettre « " + item.title + " » à sa place ?", "Il pourra de nouveau être ouvert, et l'antivirus ne le signalera plus.", "Remettre")) act({"restore", item.key}, false);
}

void erase_file(GtkButton *, gpointer data)
{
    const Item item = *static_cast<Item *>(data);
    if (confirm("Supprimer « " + item.title + " » pour toujours ?", "Il ne pourra plus être récupéré.", "Supprimer")) act({"erase", item.key}, false);
}

// --- Scan

void show_scanning(bool scanning)
{
    gtk_widget_set_visible(app.bar, scanning);
    gtk_widget_set_visible(app.stop, scanning);
    gtk_widget_set_visible(app.main, !scanning);
}

void line_read(const std::string &line)
{
    const auto parts = nexora::split(line, '\t');
    if (parts.size() == 3 && parts[0] == "progress") {
        const double done = g_ascii_strtod(parts[1].c_str(), nullptr), total = g_ascii_strtod(parts[2].c_str(), nullptr);
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.bar), total > 0 ? done / total : 0);
        if (done == 0) gtk_label_set_text(GTK_LABEL(app.detail), ("Chargement des signatures, puis " + plural(static_cast<unsigned long>(total), "fichier", "fichiers") + ". Compte une vingtaine de secondes.").c_str());
        else gtk_label_set_text(GTK_LABEL(app.detail), (parts[1] + " fichiers sur " + parts[2]).c_str());
    } else if (parts.size() == 3 && parts[0] == "found") {
        const std::string path = readable(parts[1]);
        app.suspects++;
        add_row(app.found, "dialog-error", last_part(path), parts[2] + "\n" + path, {{"Mettre en quarantaine", G_CALLBACK(keep_file)}, {"Ignorer", G_CALLBACK(ignore_file)}}, {parts[1], parts[2], last_part(path), nullptr});
    } else if (parts.size() == 3 && parts[0] == "strange") {
        const std::string path = readable(parts[1]);
        app.strange++;
        add_row(app.found, "dialog-warning", last_part(path), "Lancé tout seul : " + parts[2] + "\n" + path, {}, {parts[1], "", last_part(path), nullptr});
    } else if (parts.size() == 3 && parts[0] == "end") {
        app.files = g_ascii_strtoull(parts[1].c_str(), nullptr, 10);
        app.skipped = g_ascii_strtoull(parts[2].c_str(), nullptr, 10);
        app.finished = true;
    }
}

void scan(std::vector<std::string> targets)
{
    if (app.busy) return;
    say("", GTK_MESSAGE_INFO);
    clear(app.found);
    app.suspects = app.strange = app.moved = app.ignored = 0;
    app.files = app.skipped = 0;
    app.stopped = app.finished = false;
    for (GtkWidget *widget : {app.found, app.found_title, app.all}) gtk_widget_hide(widget);
    set_busy(true);
    paint(nullptr, "Analyse en cours", "Recherche des fichiers...");
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.bar), 0);
    show_scanning(true);
    targets.insert(targets.begin(), {program, "scan", "--machine"});
    app.scan = nexora::follow(targets, line_read, [](int code, const std::string &, const std::string &err) {
        app.scan = nullptr;
        set_busy(false);
        show_scanning(false);
        if (app.finished && (code == 0 || code == 6)) show_result();
        else if (app.stopped) paint("warning", "Analyse arrêtée", "Le reste des fichiers n'a pas été lu.");
        else paint("warning", "L'analyse n'a pas pu se faire", err.empty() ? "Le résultat n'est pas fiable." : nexora::trim(err));
        app.finished = app.finished || app.stopped || code != 0;
        refresh();
    });
}

void choose(GtkFileChooserAction what)
{
    GtkWidget *dialog = gtk_file_chooser_dialog_new(what == GTK_FILE_CHOOSER_ACTION_OPEN ? "Fichier à analyser" : "Dossier ou clé à analyser", GTK_WINDOW(app.window), what, "Annuler", GTK_RESPONSE_CANCEL, "Analyser", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dialog), TRUE);
    std::vector<std::string> targets = {"--"};
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        GSList *names = gtk_file_chooser_get_uris(GTK_FILE_CHOOSER(dialog));
        for (GSList *name = names; name; name = name->next) targets.push_back(static_cast<char *>(name->data));
        g_slist_free_full(names, g_free);
    }
    gtk_widget_destroy(dialog);
    if (targets.size() > 1) scan(targets);
}

void press_main(GtkButton *, gpointer)
{
    if (app.action == "scan") return scan({"quick"});
    if (app.action == "install" && !confirm("Installer l'antivirus ?", "NEXORA installe ClamAV et télécharge ses signatures, environ 400 Mo. Elles seront mises à jour chaque jour.", "Installer")) return;
    app.finished = false;
    act({app.action}, true);
    paint(nullptr, "Téléchargement en cours", "Cela peut prendre quelques minutes.");
}

void press_stop(GtkButton *, gpointer)
{
    app.stopped = true;
    if (app.scan) g_subprocess_send_signal(app.scan, SIGTERM);
}

gboolean change_guard(GtkSwitch *, gboolean wanted, gpointer)
{
    if (app.updating) return FALSE;
    act({"guard", wanted ? "on" : "off"}, false);
    return TRUE;
}

gboolean change_daily(GtkSwitch *, gboolean wanted, gpointer)
{
    if (app.updating) return FALSE;
    act({"daily", wanted ? "on" : "off"}, true);
    return TRUE;
}

gboolean change_watch(GtkSwitch *, gboolean wanted, gpointer)
{
    if (app.updating) return FALSE;
    act({shield, wanted ? "on" : "off"}, true);
    return TRUE;
}

// --- What the PC says

void show_shield(const std::string &text)
{
    const bool on = nexora::pairs(text)["on"] == "1";
    app.updating = true;
    gtk_switch_set_active(GTK_SWITCH(app.watch), on);
    gtk_switch_set_state(GTK_SWITCH(app.watch), on);
    app.updating = false;
}

// Programs that the shield stopped. They wait here until somebody decides.
void show_paused(const std::string &text)
{
    clear(app.paused);
    int count = 0;
    for (const auto &line : nexora::lines(text)) {
        const auto parts = nexora::split(line, '\t');
        if (parts.size() != 7 || parts[2] != "paused") continue;
        count++;
        add_row(app.paused, "dialog-warning", parts[5], parts[6], {
            {"Arrêter", G_CALLBACK(+[](GtkButton *, Item *item) { act({shield, "stop", item->key}, false); })},
            {"Laisser repartir", G_CALLBACK(+[](GtkButton *, Item *item) {
                if (confirm("Laisser repartir ce programme ?", "Il pourra refaire la même chose, maintenant et plus tard. Fais-le seulement si c'est toi qui l'as lancé pour ça.", "Laisser repartir")) act({shield, "allow", item->key}, true);
            })}}, {parts[0], parts[4], parts[5]});
    }
    gtk_widget_set_visible(app.paused, count > 0);
    gtk_widget_set_visible(app.paused_title, count > 0);
}

void show_status(const std::string &text)
{
    auto values = nexora::pairs(text);
    const bool installed = values["program"] == "1", ready = installed && values["signatures"] == "1";
    const long long days = g_ascii_strtoll(values["days"].c_str(), nullptr, 10);
    app.action = !installed ? "install" : !ready ? "update" : "scan";
    gtk_button_set_label(GTK_BUTTON(app.main), !installed ? "Installer l'antivirus" : !ready ? "Télécharger les signatures" : "Analyse rapide");
    gtk_widget_set_sensitive(app.choices, ready && !app.busy);
    // Files chosen in the file manager, now that the antivirus has answered.
    if (!app.asked.empty()) {
        const auto files = std::exchange(app.asked, {});
        if (ready) return scan(files);
    }
    // The result of a scan stays until the next one.
    if (!app.finished) {
        if (!installed) paint("warning", "Antivirus pas encore installé", "NEXORA utilise ClamAV, un antivirus libre. Il demande environ 400 Mo et 1,3 Go de mémoire libre pendant une analyse.");
        else if (!ready) paint("warning", "Les signatures manquent", "Sans elles, aucun virus ne peut être reconnu.");
        else if (days > 7) paint("warning", "Signatures anciennes", "Elles ont " + std::to_string(days) + " jours. Allume la mise à jour de chaque jour ci-dessous.");
        else paint(nullptr, "Prêt à analyser", "Signatures " + std::string(days == 0 ? "à jour" : "de moins de " + std::to_string(days + 1) + " jours") + ".  Dernière analyse : " + (values["last"] == "0" ? "jamais" : date(values["last"])) + ".");
    }
    app.updating = true;
    gtk_switch_set_active(GTK_SWITCH(app.guard), values["guard"] == "1");
    gtk_switch_set_state(GTK_SWITCH(app.guard), values["guard"] == "1");
    gtk_switch_set_active(GTK_SWITCH(app.daily), values["daily"] == "1");
    gtk_switch_set_state(GTK_SWITCH(app.daily), values["daily"] == "1");
    app.updating = false;
    gtk_widget_set_sensitive(app.guard, ready || values["guard"] == "1");
    gtk_widget_set_sensitive(app.daily, installed);
    gtk_label_set_text(GTK_LABEL(app.guard_help), ("Lit chaque nouveau fichier de « " + last_part(readable(values["folder"])) + " ». Demande 1,3 Go de mémoire pendant quelques secondes.").c_str());
}

void show_kept(const std::string &text)
{
    clear(app.kept);
    for (const auto &line : nexora::lines(text)) {
        const auto parts = nexora::split(line, '\t');
        if (parts.size() != 4) continue;
        const std::string path = readable(parts[1]);
        add_row(app.kept, "security-high", last_part(path), parts[2] + "\n" + path + "\n" + date(parts[3]), {{"Remettre", G_CALLBACK(restore_file)}, {"Supprimer", G_CALLBACK(erase_file)}}, {parts[0], parts[2], last_part(path), nullptr});
    }
}

void show_history(const std::string &text)
{
    clear(app.history);
    for (const auto &line : nexora::lines(text)) {
        const auto parts = nexora::split(line, '\t');
        if (parts.size() != 5) continue;
        const char *kind = parts[1] == "quick" ? "Analyse rapide" : parts[1] == "full" ? "Analyse complète" : parts[1] == "download" ? "Téléchargement" : "Analyse choisie";
        const bool clean = parts[3] == "0";
        add_row(app.history, clean ? "object-select-symbolic" : "dialog-error", std::string(kind) + "  •  " + date(parts[0]),
            plural(number(parts[2]), "fichier lu, ", "fichiers lus, ") + (clean ? "aucun suspect" : plural(number(parts[3]), "suspect", "suspects"))
                + (parts[4] == "0" ? "" : ", " + plural(number(parts[4]), "non lisible", "non lisibles")), {}, {});
    }
}

void refresh()
{
    start({program, "status", "--machine"}, "", [](int code, const std::string &text, const std::string &) { if (code == 0 && !app.busy) show_status(text); });
    start({program, "quarantine", "--machine"}, "", [](int code, const std::string &text, const std::string &) { if (code == 0) show_kept(text); });
    start({program, "history", "--machine"}, "", [](int code, const std::string &text, const std::string &) { if (code == 0) show_history(text); });
    start({shield, "status", "--machine"}, "", [](int code, const std::string &text, const std::string &) { if (code == 0 && !app.busy) show_shield(text); });
    start({shield, "list", "--machine"}, "", [](int code, const std::string &text, const std::string &) { show_paused(code == 0 ? text : ""); });
}

// --- Window

GtkWidget *option(const char *title, GtkWidget *help, GtkWidget *control)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_box_pack_start(GTK_BOX(names), label(title, nullptr), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(names), help, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), names, TRUE, TRUE, 0);
    gtk_widget_set_valign(control, GTK_ALIGN_CENTER);
    gtk_box_pack_end(GTK_BOX(box), control, FALSE, FALSE, 0);
    return box;
}

GtkWidget *list(const char *empty)
{
    GtkWidget *widget = gtk_list_box_new(), *text = gtk_label_new(empty);
    gtk_style_context_add_class(gtk_widget_get_style_context(widget), "nx-list");
    gtk_style_context_add_class(gtk_widget_get_style_context(widget), "frame");
    gtk_style_context_add_class(gtk_widget_get_style_context(text), "dim-label");
    g_object_set(text, "margin", 24, "justify", GTK_JUSTIFY_CENTER, "wrap", TRUE, nullptr);
    gtk_widget_show(text);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(widget), text);
    return widget;
}

GtkWidget *page(GtkWidget *stack, const char *name, const char *title)
{
    GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr), *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_set_border_width(GTK_CONTAINER(box), 18);
    gtk_container_add(GTK_CONTAINER(scroll), box);
    gtk_stack_add_titled(GTK_STACK(stack), scroll, name, title);
    return box;
}

void put(GtkWidget *box, GtkWidget *widget) { gtk_box_pack_start(GTK_BOX(box), widget, FALSE, FALSE, 0); }

void activate(GtkApplication *application, gpointer)
{
    if (app.window) return gtk_window_present(GTK_WINDOW(app.window));
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, style, -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);

    app.window = gtk_application_window_new(application);
    gtk_window_set_default_size(GTK_WINDOW(app.window), 620, 660);
    gtk_window_set_title(GTK_WINDOW(app.window), "NEXORA Antivirus");
    gtk_window_set_icon_name(GTK_WINDOW(app.window), "org.nexora.antivirus");
    GtkWidget *header = gtk_header_bar_new(), *stack = gtk_stack_new(), *tabs = gtk_stack_switcher_new();
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header), TRUE);
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(tabs), GTK_STACK(stack));
    gtk_header_bar_set_custom_title(GTK_HEADER_BAR(header), tabs);
    gtk_window_set_titlebar(GTK_WINDOW(app.window), header);

    app.info = gtk_info_bar_new();
    app.message = label("", nullptr, true);
    gtk_label_set_selectable(GTK_LABEL(app.message), TRUE);
    gtk_container_add(GTK_CONTAINER(gtk_info_bar_get_content_area(GTK_INFO_BAR(app.info))), app.message);
    gtk_info_bar_set_show_close_button(GTK_INFO_BAR(app.info), TRUE);
    g_signal_connect(app.info, "response", G_CALLBACK(+[](GtkInfoBar *bar, int, gpointer) { gtk_widget_hide(GTK_WIDGET(bar)); }), nullptr);

    GtkWidget *home = page(stack, "scan", "Analyse");
    app.card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_style_context_add_class(gtk_widget_get_style_context(app.card), "nx-card");
    app.title = label("NEXORA Antivirus", "nx-title");
    app.detail = label("", "nx-detail", true);
    app.bar = gtk_progress_bar_new();
    app.main = gtk_button_new_with_label("Analyse rapide");
    app.stop = gtk_button_new_with_label("Arrêter");
    for (GtkWidget *button : {app.main, app.stop}) {
        gtk_widget_set_halign(button, GTK_ALIGN_START);
        gtk_style_context_add_class(gtk_widget_get_style_context(button), "nx-main");
    }
    g_signal_connect(app.main, "clicked", G_CALLBACK(press_main), nullptr);
    g_signal_connect(app.stop, "clicked", G_CALLBACK(press_stop), nullptr);
    for (GtkWidget *widget : {app.title, app.detail, app.bar, app.main, app.stop}) put(app.card, widget);
    put(home, app.card);

    app.paused_title = label("En pause : à toi de décider", "nx-section");
    app.paused = list("");
    put(home, app.paused_title);
    put(home, app.paused);

    app.choices = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_set_homogeneous(GTK_BOX(app.choices), TRUE);
    GtkWidget *full = gtk_button_new_with_label("Analyse complète"), *file = gtk_button_new_with_label("Des fichiers"), *folder = gtk_button_new_with_label("Un dossier ou une clé");
    gtk_widget_set_tooltip_text(full, "Tous les fichiers que tu peux lire. Cela peut durer plus d'une heure.");
    g_signal_connect(full, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { scan({"full"}); }), nullptr);
    g_signal_connect(file, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { choose(GTK_FILE_CHOOSER_ACTION_OPEN); }), nullptr);
    g_signal_connect(folder, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { choose(GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER); }), nullptr);
    for (GtkWidget *button : {full, file, folder}) gtk_box_pack_start(GTK_BOX(app.choices), button, TRUE, TRUE, 0);
    put(home, app.choices);

    app.found_title = label("Trouvé", "nx-section");
    app.found = list("");
    app.all = gtk_button_new_with_label("Tout mettre en quarantaine");
    gtk_widget_set_halign(app.all, GTK_ALIGN_END);
    g_signal_connect(app.all, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { keep_next(); }), nullptr);
    for (GtkWidget *widget : {app.found_title, app.found, app.all}) put(home, widget);

    app.settings = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    app.guard = gtk_switch_new();
    app.daily = gtk_switch_new();
    app.guard_help = label("", "dim-label", true);
    g_signal_connect(app.guard, "state-set", G_CALLBACK(change_guard), nullptr);
    g_signal_connect(app.daily, "state-set", G_CALLBACK(change_daily), nullptr);
    put(app.settings, option("Surveiller les téléchargements", app.guard_help, app.guard));
    put(app.settings, option("Signatures à jour chaque jour", label("Télécharge les nouveautés de ClamAV. Rien n'est envoyé.", "dim-label", true), app.daily));
    app.watch = gtk_switch_new();
    g_signal_connect(app.watch, "state-set", G_CALLBACK(change_watch), nullptr);
    put(app.settings, option("Surveiller ce que font les programmes", label("Depuis le noyau. Un programme qui rend tes fichiers illisibles ou qui vole tes mots de passe est mis en pause.", "dim-label", true), app.watch));
    put(home, label("Protection", "nx-section"));
    put(home, app.settings);

    GtkWidget *quarantine = page(stack, "quarantine", "Quarantaine"), *past = page(stack, "history", "Historique");
    put(quarantine, label("Ces fichiers ne peuvent plus être ouverts ni lancés. Ils restent ici tant que tu ne décides rien.", "dim-label", true));
    app.kept = list("La quarantaine est vide.");
    put(quarantine, app.kept);
    app.history = list("Aucune analyse pour l'instant.");
    put(past, app.history);

    GtkWidget *all = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    put(all, app.info);
    gtk_box_pack_start(GTK_BOX(all), stack, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(app.window), all);
    gtk_widget_show_all(app.window);
    for (GtkWidget *widget : {app.info, app.found, app.found_title, app.all, app.paused, app.paused_title}) gtk_widget_hide(widget);
    show_scanning(false);
    refresh();
}

// "Analyse with NEXORA" in the file manager.
void opened(GApplication *application, GFile **files, int count, const char *, gpointer)
{
    app.asked = {"--"};
    for (int i = 0; i < count; i++) {
        char *uri = g_file_get_uri(files[i]);
        app.asked.push_back(uri);
        g_free(uri);
    }
    const bool already = app.window != nullptr;
    activate(GTK_APPLICATION(application), nullptr);
    if (already) refresh();
}

}

int main(int argc, char **argv)
{
    // The menu, the notifications and the file manager all start this program. It
    // keeps its name, so that the bar shows the same icon for both windows.
    if (access(larger, X_OK) == 0 && !g_getenv("NEXORA_LIGHT_WINDOW")) execv(larger, argv);
    g_set_prgname("nexora-antivirus-center");
    GtkApplication *application = gtk_application_new("org.nexora.antivirus", G_APPLICATION_HANDLES_OPEN);
    g_signal_connect(application, "activate", G_CALLBACK(activate), nullptr);
    g_signal_connect(application, "open", G_CALLBACK(opened), nullptr);
    const int status = g_application_run(G_APPLICATION(application), argc, argv);
    // Closing the window also ends a scan that is running.
    if (app.scan) g_subprocess_send_signal(app.scan, SIGTERM);
    g_object_unref(application);
    return status;
}
