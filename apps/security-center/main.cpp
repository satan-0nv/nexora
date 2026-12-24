#include "common/async.hpp"
#include "common/process.hpp"
#include "common/text.hpp"
#include "security/checks.hpp"
#include "security/usb.hpp"

#include <gtk/gtk.h>

#include <fstream>
#include <unistd.h>

namespace {

using nexora::security::Check;
using nexora::security::Level;

const char *const style =
    ".nx-card { border-radius: 14px; padding: 20px; background: linear-gradient(135deg, #26343a, #172126); color: #f2f7f4; }"
    ".nx-card.good { background: linear-gradient(135deg, #1f8f63, #12634a); }"
    ".nx-card.attention { background: linear-gradient(135deg, #b9772a, #7f4c17); }"
    ".nx-card.critical { background: linear-gradient(135deg, #b23b3b, #741f27); }"
    ".nx-title { font-size: 1.4em; font-weight: 700; }"
    ".nx-detail { opacity: .85; }"
    ".nx-section { font-weight: 700; margin-top: 4px; }"
    ".nx-list { border-radius: 10px; }"
    ".nx-list row { padding: 9px 10px; }"
    ".nx-name { font-weight: 600; }"
    ".nx-good { color: #3fb27f; } .nx-attention { color: #d98f3a; } .nx-critical { color: #d9534f; }";

struct App {
    GtkWidget *window = nullptr, *card = nullptr, *title = nullptr, *detail = nullptr, *list = nullptr;
    GtkWidget *bar = nullptr, *message = nullptr, *spinner = nullptr, *tools = nullptr, *again = nullptr, *save = nullptr;
    std::vector<Check> checks;
    bool busy = false;
};

App app;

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
    gtk_widget_set_visible(app.bar, !text.empty());
}

void set_busy(bool busy)
{
    app.busy = busy;
    for (GtkWidget *widget : {app.list, app.tools, app.again}) gtk_widget_set_sensitive(widget, !busy);
    gtk_widget_set_sensitive(app.save, !busy && !app.checks.empty());
    busy ? gtk_spinner_start(GTK_SPINNER(app.spinner)) : gtk_spinner_stop(GTK_SPINNER(app.spinner));
}

void refresh();

// A long answer (a list of files) gets a window of its own, that can be copied.
void show_result(const char *title, const std::string &text)
{
    GtkWidget *dialog = gtk_dialog_new_with_buttons(title, GTK_WINDOW(app.window), GTK_DIALOG_MODAL, "Fermer", GTK_RESPONSE_CLOSE, nullptr);
    GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr), *view = gtk_text_view_new();
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)), nexora::trim(text).c_str(), -1);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
    g_object_set(view, "margin", 12, nullptr);
    gtk_widget_set_size_request(scroll, 560, 320);
    gtk_container_add(GTK_CONTAINER(scroll), view);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), scroll, TRUE, TRUE, 0);
    gtk_widget_show_all(dialog);
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}

bool confirm(const char *question, const char *detail, const char *action)
{
    GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(app.window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", question);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", detail);
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Annuler", GTK_RESPONSE_CANCEL, action, GTK_RESPONSE_OK, nullptr);
    const int answer = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    return answer == GTK_RESPONSE_OK;
}

// "result" is the title of the window for a long answer. Without it, the answer
// goes in the bar and the checks are done again, since something has changed.
void act(std::vector<std::string> command, bool administrator, const char *result = nullptr, std::function<void()> missing = {})
{
    if (app.busy) return;
    command.insert(command.begin(), "/usr/bin/nexora-security");
    if (administrator) command.insert(command.begin(), "pkexec");
    say("", GTK_MESSAGE_INFO);
    set_busy(true);
    nexora::start(command, "", [administrator, result, missing](int code, const std::string &out, const std::string &err) {
        set_busy(false);
        if (code == 3 && missing) return missing();
        if (result && (code == 0 || code == 6)) return show_result(result, out);
        // pkexec gives 126 or 127 when the password dialog is closed.
        if (administrator && (code == 126 || code == 127)) return say("Action annulée : l'identification n'a pas été faite.", GTK_MESSAGE_WARNING);
        say(code == 0 ? out : err.empty() ? "L'action a échoué." : err, code == 0 ? GTK_MESSAGE_INFO : GTK_MESSAGE_ERROR);
        if (!result) refresh();
    });
}

void update_system()
{
    nexora::start({"/usr/local/lib/nexora/run-in-terminal", "nexora-update"}, "", [](int code, const std::string &, const std::string &err) {
        if (code != 0 && !err.empty()) say(err, GTK_MESSAGE_ERROR);
        refresh();
    });
}

GtkWidget *plain_dialog(const char *title, const std::string &text, GtkWidget **box)
{
    GtkWidget *dialog = gtk_dialog_new_with_buttons(title, GTK_WINDOW(app.window), GTK_DIALOG_MODAL, "Fermer", GTK_RESPONSE_CLOSE, nullptr);
    *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_container_set_border_width(GTK_CONTAINER(*box), 16);
    GtkWidget *words = label(text, nullptr);
    gtk_label_set_max_width_chars(GTK_LABEL(words), 60);
    gtk_box_pack_start(GTK_BOX(*box), words, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), *box, TRUE, TRUE, 0);
    return dialog;
}

void show_usb(GtkButton *, gpointer)
{
    if (app.busy) return;
    bool on = false;
    // Only reads a few small files: quick enough to wait for.
    const auto sticks = nexora::security::sticks_from_machine(nexora::run({"/usr/bin/nexora-security", "usb", "--machine"}).out, on);
    GtkWidget *box = nullptr;
    GtkWidget *dialog = plain_dialog("Clés USB", on
        ? "Les clés et les disques USB inconnus sont bloqués dès qu'on les branche. Claviers, souris et téléphones ne sont pas concernés."
        : "Tu peux bloquer les clés et les disques USB que tu n'as pas autorisés. Ceux qui sont branchés maintenant resteront autorisés. Claviers, souris et téléphones ne sont pas concernés.", &box);
    gtk_dialog_add_button(GTK_DIALOG(dialog), on ? "Ne plus bloquer" : "Bloquer les clés inconnues", 1);

    GtkWidget *list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(list), GTK_SELECTION_NONE);
    gtk_style_context_add_class(gtk_widget_get_style_context(list), "nx-list");
    gtk_style_context_add_class(gtk_widget_get_style_context(list), "frame");
    for (std::size_t i = 0; i < sticks.size(); i++) {
        const auto &stick = sticks[i];
        GtkWidget *line = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_box_pack_start(GTK_BOX(names), label(stick.name, "nx-name"), FALSE, FALSE, 0);
        const std::string about = stick.blocked ? "Bloquée" : stick.allowed ? "Autorisée" : "Branchée, pas dans la liste";
        gtk_box_pack_start(GTK_BOX(names), label(about + (stick.plugged ? "" : ", pas branchée") + "\n" + stick.key, "dim-label"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(line), names, TRUE, TRUE, 0);
        // Even numbers allow a stick, odd numbers forget it.
        GtkWidget *button = gtk_button_new_with_label(stick.allowed ? "Oublier" : "Autoriser");
        gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
        g_object_set_data(G_OBJECT(button), "answer", GINT_TO_POINTER(static_cast<int>(10 + i * 2 + stick.allowed)));
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton *pressed, gpointer owner) {
            gtk_dialog_response(GTK_DIALOG(owner), GPOINTER_TO_INT(g_object_get_data(G_OBJECT(pressed), "answer")));
        }), dialog);
        gtk_box_pack_end(GTK_BOX(line), button, FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(list), line);
    }
    if (sticks.empty()) gtk_box_pack_start(GTK_BOX(box), label("Aucune clé branchée ni autorisée.", "dim-label"), FALSE, FALSE, 0);
    GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), TRUE);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(scroll), 320);
    gtk_container_add(GTK_CONTAINER(scroll), list);
    if (!sticks.empty()) gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);
    gtk_widget_show_all(dialog);
    const int answer = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);

    if (answer == 1) act({"usb", on ? "off" : "on"}, true);
    if (answer >= 10) act({"usb", answer % 2 ? "forget" : "allow", sticks[static_cast<std::size_t>(answer - 10) / 2].key}, true);
}

// KDE Connect needs two ranges of ports. The rules themselves can only be read by
// the administrator, but not the list of the ports that were opened.
bool phone_allowed()
{
    bool tcp = false, udp = false;
    std::ifstream ports("/etc/nexora/firewall.ports");
    for (std::string line; std::getline(ports, line);) {
        tcp = tcp || line == "1714-1764/tcp";
        udp = udp || line == "1714-1764/udp";
    }
    return tcp && udp;
}

void show_phone(GtkButton *, gpointer)
{
    if (app.busy) return;
    const bool on = phone_allowed();
    GtkWidget *box = nullptr;
    GtkWidget *dialog = plain_dialog("Téléphone (KDE Connect)", on
        ? "Un téléphone du même réseau peut trouver ce PC. Il faut encore accepter son association dans KDE Connect."
        : "Le pare-feu empêche un téléphone de trouver ce PC. L'autoriser ouvre les ports 1714 à 1764 aux autres appareils du réseau. Évite de le faire sur un Wi-Fi public.", &box);
    gtk_dialog_add_button(GTK_DIALOG(dialog), on ? "Bloquer" : "Autoriser", 1);
    gtk_widget_show_all(dialog);
    const int answer = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    if (answer == 1) act({"firewall", on ? "deny" : "allow", "kdeconnect"}, true);
}

void show_alerts(GtkButton *, gpointer)
{
    if (app.busy) return;
    const std::string now = nexora::trim(nexora::run({"/usr/bin/nexora-security", "alerts", "state"}).out);
    GtkWidget *box = nullptr;
    GtkWidget *dialog = plain_dialog("Alertes", now == "unreadable"
        ? "Ce compte n'a pas le droit de lire le journal du système : les alertes en direct ne marchent que pour un administrateur."
        : "NEXORA prévient sur le bureau quand une clé USB est bloquée, quand des mots de passe sont refusés plusieurs fois, quand le pare-feu s'éteint, quand AppArmor refuse une action, ou quand un compte ou un administrateur est ajouté. Rien ne quitte ce PC.", &box);
    if (now != "unreadable") {
        gtk_box_pack_start(GTK_BOX(box), label(now == "on" ? "Alertes en direct : allumées" : "Alertes en direct : éteintes", "nx-name"), FALSE, FALSE, 0);
        gtk_dialog_add_button(GTK_DIALOG(dialog), now == "on" ? "Éteindre" : "Allumer", 1);
        gtk_dialog_add_button(GTK_DIALOG(dialog), "Voir les 7 derniers jours", 2);
    }
    gtk_widget_show_all(dialog);
    const int answer = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    if (answer == 1) act({"alerts", now == "on" ? "off" : "on"}, false);
    if (answer == 2) act({"alerts"}, false, "Alertes des 7 derniers jours");
}

void press_action(GtkButton *, gpointer data)
{
    const std::string action = static_cast<const char *>(data);
    if (action == "firewall-on") act({"firewall", "on"}, true);
    if (action == "update") update_system();
    if (action == "usb") show_usb(nullptr, nullptr);
    if (action == "apparmor-on" && confirm("Activer AppArmor ?", "La protection commence au prochain démarrage. Si un programme ne marche plus ensuite, « nexora-security apparmor off » revient en arrière, et le menu de démarrage garde une entrée de secours sans AppArmor.", "Activer"))
        act({"apparmor", "on"}, true);
}

GtkWidget *row(const Check &check)
{
    static const std::vector<std::pair<const char *, const char *>> looks = {
        {"object-select-symbolic", "Normal"}, {"dialog-information-symbolic", "Information"}, {"dialog-question-symbolic", "Non vérifié"},
        {"dialog-warning-symbolic", "Attention"}, {"dialog-error-symbolic", "Critique"}};
    const auto &[icon, meaning] = looks[static_cast<std::size_t>(check.level)];
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GtkWidget *image = gtk_image_new_from_icon_name(icon, GTK_ICON_SIZE_LARGE_TOOLBAR);
    gtk_widget_set_valign(image, GTK_ALIGN_START);
    // The level in words too: a color or a small icon is not enough for everybody.
    gtk_widget_set_tooltip_text(image, meaning);
    if (check.level == Level::critical) gtk_style_context_add_class(gtk_widget_get_style_context(image), "nx-critical");
    if (check.level == Level::attention) gtk_style_context_add_class(gtk_widget_get_style_context(image), "nx-attention");
    if (check.level == Level::good) gtk_style_context_add_class(gtk_widget_get_style_context(image), "nx-good");
    gtk_box_pack_start(GTK_BOX(box), image, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(names), label(check.title + (check.level >= Level::unknown ? std::string(" : ") + meaning : ""), "nx-name"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(names), label(check.text, "dim-label"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), names, TRUE, TRUE, 0);
    const char *text = check.action == "firewall-on" ? "Allumer" : check.action == "apparmor-on" ? "Activer" : check.action == "update" ? "Mettre à jour" : check.action == "usb" ? "Régler" : nullptr;
    if (text) {
        GtkWidget *button = gtk_button_new_with_label(text);
        gtk_widget_set_valign(button, GTK_ALIGN_CENTER);
        g_signal_connect_data(button, "clicked", G_CALLBACK(press_action), g_strdup(check.action.c_str()), [](gpointer data, GClosure *) { g_free(data); }, G_CONNECT_DEFAULT);
        gtk_box_pack_end(GTK_BOX(box), button, FALSE, FALSE, 0);
    }
    GtkWidget *result = gtk_list_box_row_new();
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(result), FALSE);
    gtk_list_box_row_set_selectable(GTK_LIST_BOX_ROW(result), FALSE);
    gtk_container_add(GTK_CONTAINER(result), box);
    return result;
}

void show_checks()
{
    const Level level = nexora::security::worst(app.checks);
    GtkStyleContext *context = gtk_widget_get_style_context(app.card);
    for (const char *name : {"good", "attention", "critical"}) gtk_style_context_remove_class(context, name);
    if (level == Level::good) gtk_style_context_add_class(context, "good");
    if (level == Level::attention) gtk_style_context_add_class(context, "attention");
    if (level == Level::critical) gtk_style_context_add_class(context, "critical");
    int fix = 0, unknown = 0;
    for (const auto &check : app.checks) {
        fix += check.level >= Level::attention;
        unknown += check.level == Level::unknown;
    }
    gtk_label_set_text(GTK_LABEL(app.title), nexora::security::headline(level).c_str());
    std::string detail = std::to_string(app.checks.size()) + " points vérifiés à l'instant";
    if (fix) detail += ", " + std::to_string(fix) + " à regarder";
    if (unknown) detail += ", " + std::to_string(unknown) + " sans réponse";
    gtk_label_set_text(GTK_LABEL(app.detail), (detail + ". Aucun outil ne peut garantir qu'un PC est sûr.").c_str());

    gtk_container_foreach(GTK_CONTAINER(app.list), [](GtkWidget *child, gpointer) { gtk_widget_destroy(child); }, nullptr);
    // What needs a decision comes first, the rest keeps its usual order.
    for (const bool urgent : {true, false})
        for (const auto &check : app.checks)
            if ((check.level >= Level::attention) == urgent) gtk_container_add(GTK_CONTAINER(app.list), row(check));
    gtk_widget_show_all(app.list);
}

void refresh()
{
    if (app.busy) return;
    set_busy(true);
    const auto finish = [](const std::string &text) {
        app.checks = nexora::security::from_machine(text);
        show_checks();
        set_busy(false);
    };
    // Reading the firewall rules needs root. A policy allows exactly this command,
    // which changes nothing, without asking for a password.
    nexora::start({"pkexec", "/usr/bin/nexora-security", "status", "--machine"}, "", [finish](int code, const std::string &out, const std::string &) {
        if (code == 0 && !out.empty()) return finish(out);
        nexora::start({"/usr/bin/nexora-security", "status", "--machine"}, "", [finish](int, const std::string &part, const std::string &) { finish(part); });
    });
}

void install_antivirus()
{
    if (confirm("Installer l'antivirus ?", "ClamAV et ses signatures prennent environ 400 Mo. Il n'analyse que ce que tu lui demandes, et ne remplace pas la prudence.", "Installer")) act({"antivirus", "install"}, true);
}

void scan(GtkFileChooserAction kind)
{
    GtkWidget *dialog = gtk_file_chooser_dialog_new("Que faut-il analyser ?", GTK_WINDOW(app.window), kind, "Annuler", GTK_RESPONSE_CANCEL, "Analyser", GTK_RESPONSE_ACCEPT, nullptr);
    const char *downloads = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
    if (downloads) gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(dialog), downloads);
    std::string path;
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        char *name = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
        if (name) path = name;
        g_free(name);
    }
    gtk_widget_destroy(dialog);
    if (!path.empty()) act({"scan", path}, false, "Résultat de l'analyse", install_antivirus);
}

void open_ports(GtkButton *, gpointer)
{
    GtkWidget *dialog = gtk_dialog_new_with_buttons("Ports du pare-feu", GTK_WINDOW(app.window), GTK_DIALOG_MODAL, "Annuler", GTK_RESPONSE_CANCEL, "Fermer le port", 1, "Ouvrir le port", 2, nullptr);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), *entry = gtk_entry_new();
    gtk_container_set_border_width(GTK_CONTAINER(box), 16);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "22/tcp ou 1714-1764/udp");
    gtk_box_pack_start(GTK_BOX(box), label("Un port ouvert laisse les autres appareils du réseau joindre un programme de ce PC. N'ouvre que ce que tu connais.", nullptr), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), box);
    gtk_widget_show_all(dialog);
    const int answer = gtk_dialog_run(GTK_DIALOG(dialog));
    const std::string port = nexora::trim(gtk_entry_get_text(GTK_ENTRY(entry)));
    gtk_widget_destroy(dialog);
    if ((answer == 1 || answer == 2) && !port.empty()) act({"firewall", answer == 2 ? "allow" : "deny", port}, true);
}

void save_report(GtkButton *, gpointer)
{
    GtkWidget *dialog = gtk_file_chooser_dialog_new("Enregistrer le rapport", GTK_WINDOW(app.window), GTK_FILE_CHOOSER_ACTION_SAVE, "Annuler", GTK_RESPONSE_CANCEL, "Enregistrer", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dialog), TRUE);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), "rapport-securite.txt");
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        char *name = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
        GDateTime *now = g_date_time_new_now_local();
        char *date = g_date_time_format(now, "%d/%m/%Y %H:%M");
        const std::string text = std::string("NEXORA Security, ") + date + "\n" + nexora::security::to_text(app.checks);
        const bool good = name && g_file_set_contents(name, text.c_str(), static_cast<gssize>(text.size()), nullptr);
        say(good ? "Rapport enregistré." : "Le rapport n'a pas pu être enregistré.", good ? GTK_MESSAGE_INFO : GTK_MESSAGE_ERROR);
        g_free(date);
        g_date_time_unref(now);
        g_free(name);
    }
    gtk_widget_destroy(dialog);
}

void open_vpn(GtkButton *, gpointer)
{
    char program[] = "nexora-vpn-center";
    char *command[] = {program, nullptr};
    if (!g_spawn_async(nullptr, command, nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, nullptr)) say("La fenêtre du VPN n'a pas pu s'ouvrir.", GTK_MESSAGE_ERROR);
}

void tool(int column, int line, const char *text, const char *tip, GCallback action, int width = 1)
{
    GtkWidget *button = gtk_button_new_with_label(text);
    gtk_widget_set_tooltip_text(button, tip);
    gtk_widget_set_hexpand(button, TRUE);
    g_signal_connect(button, "clicked", action, nullptr);
    gtk_grid_attach(GTK_GRID(app.tools), button, column, line, width, 1);
}

void activate(GtkApplication *application, gpointer)
{
    if (app.window) {
        gtk_window_present(GTK_WINDOW(app.window));
        return;
    }
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, style, -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);

    app.window = gtk_application_window_new(application);
    gtk_window_set_default_size(GTK_WINDOW(app.window), 640, 700);
    gtk_window_set_icon_name(GTK_WINDOW(app.window), "org.nexora.security");
    GtkWidget *header = gtk_header_bar_new();
    gtk_header_bar_set_title(GTK_HEADER_BAR(header), "NEXORA Security");
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header), TRUE);
    app.again = gtk_button_new_from_icon_name("view-refresh-symbolic", GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_tooltip_text(app.again, "Vérifier à nouveau");
    g_signal_connect(app.again, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { refresh(); }), nullptr);
    app.save = gtk_button_new_from_icon_name("document-save-symbolic", GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_tooltip_text(app.save, "Enregistrer un rapport");
    g_signal_connect(app.save, "clicked", G_CALLBACK(save_report), nullptr);
    app.spinner = gtk_spinner_new();
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), app.again);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), app.save);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), app.spinner);
    gtk_window_set_titlebar(GTK_WINDOW(app.window), header);

    app.bar = gtk_info_bar_new();
    app.message = label("", nullptr);
    gtk_label_set_selectable(GTK_LABEL(app.message), TRUE);
    gtk_container_add(GTK_CONTAINER(gtk_info_bar_get_content_area(GTK_INFO_BAR(app.bar))), app.message);
    gtk_info_bar_set_show_close_button(GTK_INFO_BAR(app.bar), TRUE);
    g_signal_connect(app.bar, "response", G_CALLBACK(+[](GtkInfoBar *bar, int, gpointer) { gtk_widget_hide(GTK_WIDGET(bar)); }), nullptr);

    app.card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_style_context_add_class(gtk_widget_get_style_context(app.card), "nx-card");
    app.title = label("Vérification en cours…", "nx-title");
    app.detail = label("", "nx-detail");
    gtk_box_pack_start(GTK_BOX(app.card), app.title, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(app.card), app.detail, FALSE, FALSE, 0);

    app.list = gtk_list_box_new();
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(app.list), GTK_SELECTION_NONE);
    gtk_style_context_add_class(gtk_widget_get_style_context(app.list), "nx-list");
    gtk_style_context_add_class(gtk_widget_get_style_context(app.list), "frame");

    app.tools = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(app.tools), 8);
    gtk_grid_set_column_spacing(GTK_GRID(app.tools), 8);
    gtk_grid_set_column_homogeneous(GTK_GRID(app.tools), TRUE);
    tool(0, 0, "Analyser un fichier", "Cherche des virus connus. Ne supprime rien.", G_CALLBACK(+[](GtkButton *, gpointer) { scan(GTK_FILE_CHOOSER_ACTION_OPEN); }));
    tool(1, 0, "Analyser un dossier ou une clé", "Cherche des virus connus. Ne supprime rien.", G_CALLBACK(+[](GtkButton *, gpointer) { scan(GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER); }));
    tool(0, 1, "Chercher les failles connues", "Compare tes logiciels à la liste d'Arch Linux, sur Internet", G_CALLBACK(+[](GtkButton *, gpointer) { act({"updates"}, false, "Mises à jour et failles connues"); }));
    tool(1, 1, "Vérifier les fichiers du système", "Cherche les fichiers modifiés depuis l'installation. Peut prendre quelques minutes.", G_CALLBACK(+[](GtkButton *, gpointer) { act({"integrity"}, true, "Fichiers du système"); }));
    tool(0, 2, "Ports du pare-feu", "Ouvrir ou fermer un port", G_CALLBACK(open_ports));
    tool(1, 2, "Mettre à jour l'antivirus", "Télécharge les dernières signatures", G_CALLBACK(+[](GtkButton *, gpointer) { act({"antivirus", "update"}, true, nullptr, install_antivirus); }));
    tool(0, 3, "Clés USB", "Bloquer les clés inconnues, choisir celles qui passent", G_CALLBACK(show_usb));
    tool(1, 3, "Alertes", "Alertes en direct et historique", G_CALLBACK(show_alerts));
    const bool phone = access("/usr/bin/kdeconnect-cli", X_OK) == 0;
    if (phone) tool(0, 4, "Téléphone (KDE Connect)", "Autoriser ou bloquer la connexion avec ton téléphone", G_CALLBACK(show_phone), 2);
    tool(0, phone ? 5 : 4, "Ouvrir le VPN", "Importer, connecter et protéger une connexion VPN", G_CALLBACK(open_vpn), 2);

    GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr), *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_set_border_width(GTK_CONTAINER(page), 18);
    for (GtkWidget *widget : {app.card, app.bar, app.list, label("Outils", "nx-section"), app.tools}) gtk_box_pack_start(GTK_BOX(page), widget, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(scroll), page);
    gtk_container_add(GTK_CONTAINER(app.window), scroll);
    gtk_widget_show_all(app.window);
    gtk_widget_hide(app.bar);
    refresh();
}

}

int main(int argc, char **argv)
{
    g_set_prgname("nexora-security-center");
    GtkApplication *application = gtk_application_new("org.nexora.security", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate", G_CALLBACK(activate), nullptr);
    // The alert about a blocked stick opens the list of sticks directly, also when
    // the window is already there.
    GSimpleAction *usb = g_simple_action_new("usb", nullptr);
    g_signal_connect(usb, "activate", G_CALLBACK(+[](GSimpleAction *, GVariant *, gpointer) {
        // The window first has to finish its checks.
        g_timeout_add(300, +[](gpointer) -> gboolean {
            if (!app.window || app.busy) return G_SOURCE_CONTINUE;
            show_usb(nullptr, nullptr);
            return G_SOURCE_REMOVE;
        }, nullptr);
    }), nullptr);
    g_action_map_add_action(G_ACTION_MAP(application), G_ACTION(usb));
    g_object_unref(usb);
    if (argc == 2 && std::string(argv[1]) == "--usb") {
        if (g_application_register(G_APPLICATION(application), nullptr, nullptr)) g_action_group_activate_action(G_ACTION_GROUP(application), "usb", nullptr);
        argc = 1;
    }
    const int status = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return status;
}
