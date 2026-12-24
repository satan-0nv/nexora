#include "common/async.hpp"
#include "common/text.hpp"

#include <functional>
#include <gtk/gtk.h>
#include <string>
#include <vector>

namespace {

using nexora::start;

const char *const style =
    ".nx-card { border-radius: 14px; padding: 22px; background: linear-gradient(135deg, #26343a, #172126); color: #f2f7f4; }"
    ".nx-card.on { background: linear-gradient(135deg, #1f8f63, #12634a); }"
    ".nx-card.warning { background: linear-gradient(135deg, #b9772a, #7f4c17); }"
    ".nx-title { font-size: 1.5em; font-weight: 700; }"
    ".nx-detail { opacity: .85; }"
    ".nx-section { font-weight: 700; margin-top: 4px; }"
    ".nx-list { border-radius: 10px; }"
    ".nx-list row { padding: 8px 10px; }"
    ".nx-connect { padding: 8px 26px; font-weight: 700; border-radius: 20px; }";

// What the window currently shows. "updating" is on while we move the switches
// ourselves, so that we do not take it for a click.
struct App {
    GtkWidget *window = nullptr, *card = nullptr, *title = nullptr, *detail = nullptr, *traffic = nullptr, *connect = nullptr;
    GtkWidget *fastest = nullptr;
    GtkWidget *list = nullptr, *lock = nullptr, *lan = nullptr, *trust = nullptr, *trust_help = nullptr, *spinner = nullptr, *bar = nullptr, *message = nullptr, *settings = nullptr;
    std::string selected, active, known;
    bool on = false, busy = false, updating = false, polling = false;
    unsigned long long sent = 0, received = 0;
    int silent = 0, count = 0;
    unsigned round = 0;
};

App app;

std::string bytes(unsigned long long value)
{
    char *text = g_format_size(value);
    const std::string result = text;
    g_free(text);
    return result;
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
    gtk_widget_set_sensitive(app.connect, !busy && (app.on || !app.selected.empty()));
    gtk_widget_set_sensitive(app.fastest, !busy);
    gtk_widget_set_sensitive(app.list, !busy);
    gtk_widget_set_sensitive(app.settings, !busy);
    busy ? gtk_spinner_start(GTK_SPINNER(app.spinner)) : gtk_spinner_stop(GTK_SPINNER(app.spinner));
}

void refresh();

// The window has no rights and no VPN logic: everything goes through nexora-vpn,
// in the background, so that it never freezes.
void act(std::vector<std::string> command, bool administrator, const std::string &input, const std::function<bool(int, const std::string &, const std::string &)> &then = {})
{
    if (app.busy) return;
    command.insert(command.begin(), "/usr/bin/nexora-vpn");
    if (administrator) command.insert(command.begin(), "pkexec");
    say("", GTK_MESSAGE_INFO);
    set_busy(true);
    start(command, input, [administrator, then](int code, const std::string &out, const std::string &err) {
        set_busy(false);
        const bool handled = then && then(code, out, err);
        // pkexec gives 126 or 127 when the password dialog is closed.
        if (!handled && administrator && (code == 126 || code == 127) && err.find("nexora") == std::string::npos) say("Action annulée : l'identification n'a pas été faite.", GTK_MESSAGE_WARNING);
        else if (!handled) say(code == 0 ? out : err.empty() ? "L'action a échoué." : err, code == 0 ? GTK_MESSAGE_INFO : GTK_MESSAGE_ERROR);
        app.known.clear();
        app.round = 0;
        refresh();
    });
}

GtkWidget *label(const std::string &text, const char *name, float align = 0)
{
    GtkWidget *widget = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(widget), align);
    gtk_label_set_ellipsize(GTK_LABEL(widget), PANGO_ELLIPSIZE_END);
    if (name) gtk_style_context_add_class(gtk_widget_get_style_context(widget), name);
    return widget;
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

struct Row {
    std::string uuid, name;
    bool automatic;
};

void free_row(gpointer data, GClosure *) { delete static_cast<Row *>(data); }
void free_row_data(gpointer data) { delete static_cast<Row *>(data); }

void toggle_automatic(GtkToggleButton *, gpointer data)
{
    const auto *row = static_cast<Row *>(data);
    act({"auto", row->uuid, row->automatic ? "off" : "on"}, true, "");
}

void remove_profile(GtkButton *, gpointer data)
{
    const auto *row = static_cast<Row *>(data);
    const std::string uuid = row->uuid;
    if (confirm(("Supprimer « " + row->name + " » ?").c_str(), "Ses clés seront effacées de ce PC. Garde ton fichier d'origine pour pouvoir le remettre.", "Supprimer"))
        act({"remove", uuid}, true, "");
}

void rename_profile(GtkButton *, gpointer data)
{
    const Row row = *static_cast<Row *>(data);
    GtkWidget *dialog = gtk_dialog_new_with_buttons("Nom du VPN", GTK_WINDOW(app.window), GTK_DIALOG_MODAL, "Annuler", GTK_RESPONSE_CANCEL, "Renommer", GTK_RESPONSE_OK, nullptr);
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(entry), row.name.c_str());
    gtk_entry_set_max_length(GTK_ENTRY(entry), 60);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);
    g_object_set(entry, "margin", 16, "width-chars", 32, nullptr);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), entry);
    gtk_widget_show_all(dialog);
    std::string name;
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_OK) name = nexora::trim(gtk_entry_get_text(GTK_ENTRY(entry)));
    gtk_widget_destroy(dialog);
    if (!name.empty() && name != row.name) act({"rename", row.uuid, name}, true, "");
}

void fill(const std::string &text)
{
    // The list is read every two seconds. Rebuilding it each time would make the
    // buttons jump under the mouse.
    if (text == app.known) return;
    app.known = text;
    app.updating = true;
    gtk_container_foreach(GTK_CONTAINER(app.list), [](GtkWidget *child, gpointer) { gtk_widget_destroy(child); }, nullptr);
    GtkListBoxRow *chosen = nullptr;
    bool present = false;
    app.count = 0;
    for (const auto &line : nexora::lines(text)) {
        std::vector<std::string> parts;
        std::string rest = line;
        for (std::size_t at; (at = rest.find('\t')) != std::string::npos; rest.erase(0, at + 1)) parts.push_back(rest.substr(0, at));
        parts.push_back(rest);
        if (parts.size() < 6) continue;
        GtkWidget *row = gtk_list_box_row_new(), *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_box_pack_start(GTK_BOX(box), gtk_image_new_from_icon_name(parts[5] == "1" ? "security-high-symbolic" : "network-vpn-symbolic", GTK_ICON_SIZE_LARGE_TOOLBAR), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(names), label(parts[1], nullptr), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(names), label(parts[2] + "  •  " + parts[3], "dim-label"), FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), names, TRUE, TRUE, 0);
        GtkWidget *automatic = gtk_check_button_new_with_label("Automatique");
        gtk_widget_set_tooltip_text(automatic, "Se connecter dès que le PC a du réseau");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(automatic), parts[4] == "1");
        g_signal_connect_data(automatic, "toggled", G_CALLBACK(toggle_automatic), new Row {parts[0], parts[1], parts[4] == "1"}, free_row, G_CONNECT_DEFAULT);
        GtkWidget *trash = gtk_button_new_from_icon_name("user-trash-symbolic", GTK_ICON_SIZE_BUTTON);
        gtk_button_set_relief(GTK_BUTTON(trash), GTK_RELIEF_NONE);
        gtk_widget_set_tooltip_text(trash, "Supprimer ce VPN");
        g_signal_connect_data(trash, "clicked", G_CALLBACK(remove_profile), new Row {parts[0], parts[1], false}, free_row, G_CONNECT_DEFAULT);
        GtkWidget *pencil = gtk_button_new_from_icon_name("document-edit-symbolic", GTK_ICON_SIZE_BUTTON);
        gtk_button_set_relief(GTK_BUTTON(pencil), GTK_RELIEF_NONE);
        gtk_widget_set_tooltip_text(pencil, "Renommer ce VPN");
        g_signal_connect_data(pencil, "clicked", G_CALLBACK(rename_profile), new Row {parts[0], parts[1], false}, free_row, G_CONNECT_DEFAULT);
        app.count++;
        gtk_box_pack_end(GTK_BOX(box), trash, FALSE, FALSE, 0);
        gtk_box_pack_end(GTK_BOX(box), pencil, FALSE, FALSE, 0);
        gtk_box_pack_end(GTK_BOX(box), automatic, FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(row), box);
        g_object_set_data_full(G_OBJECT(row), "row", new Row {parts[0], parts[1], false}, free_row_data);
        gtk_container_add(GTK_CONTAINER(app.list), row);
        if (!chosen || parts[0] == app.selected || parts[5] == "1") chosen = GTK_LIST_BOX_ROW(row);
        present = true;
    }
    if (!present) app.selected.clear();
    gtk_widget_show_all(app.list);
    app.updating = false;
    if (chosen) gtk_list_box_select_row(GTK_LIST_BOX(app.list), chosen);
}

std::string time_since(const std::string &start)
{
    const long long begin = g_ascii_strtoll(start.c_str(), nullptr, 10), minutes = begin > 0 ? (g_get_real_time() / G_USEC_PER_SEC - begin) / 60 : 0;
    if (minutes < 1) return "";
    return "    depuis " + (minutes < 60 ? std::to_string(minutes) + " min" : std::to_string(minutes / 60) + " h " + std::to_string(minutes % 60) + " min");
}

void show_network(const std::string &text)
{
    auto values = nexora::pairs(text);
    const std::string name = values["network"];
    app.updating = true;
    gtk_switch_set_active(GTK_SWITCH(app.trust), values["trusted"] == "1");
    gtk_switch_set_state(GTK_SWITCH(app.trust), values["trusted"] == "1");
    app.updating = false;
    gtk_widget_set_sensitive(app.trust, !name.empty());
    gtk_label_set_text(GTK_LABEL(app.trust_help), name.empty() ? "Ce PC n'est relié à aucun réseau." : ("À allumer chez toi : le VPN automatique ne se lance pas sur « " + name + " ».").c_str());
}

void show(const std::string &text)
{
    auto values = nexora::pairs(text);
    const std::string state = values["state"];
    const auto received = g_ascii_strtoull(values["received"].c_str(), nullptr, 10), sent = g_ascii_strtoull(values["sent"].c_str(), nullptr, 10);
    // We keep sending and nothing comes back: after a few rounds (two seconds each),
    // the server is probably gone, even if the tunnel still looks fine.
    app.silent = state == "on" && received == app.received && sent > app.sent + 200 ? app.silent + 1 : received == app.received && app.silent > 0 && state == "on" ? app.silent + 1 : 0;
    if (app.silent == 0) app.sent = sent;
    app.received = received;
    const bool lost = app.silent > 8, locked = values["lock"] == "1";
    app.on = state == "on" || state == "waiting";
    app.active = values["uuid"];

    GtkStyleContext *context = gtk_widget_get_style_context(app.card);
    gtk_style_context_remove_class(context, "on");
    gtk_style_context_remove_class(context, "warning");
    std::string title, detail;
    if (state == "on" && !lost) {
        gtk_style_context_add_class(context, "on");
        title = "Connecté";
        detail = values["name"] + "  •  " + values["protocol"] + "  •  " + values["server"];
        if (values["ipv4"] != "1") detail += "\nCe VPN ne couvre qu'une partie des adresses.";
        else if (values["protocol"] == "WireGuard" && values["ipv6"] != "1" && !locked) detail += "\nCe VPN ne couvre pas l'IPv6 : active le blocage ci-dessous.";
        if (values["protocol"] == "WireGuard" && values["dns"] != "1") detail += "\nCe VPN ne donne pas de DNS : cherche les fuites ci-dessous.";
    } else if (app.on) {
        gtk_style_context_add_class(context, "warning");
        title = lost ? "Le serveur ne répond plus" : "Connexion en cours";
        detail = values["name"] + "  •  " + values["server"];
    } else {
        if (locked) gtk_style_context_add_class(context, "warning");
        title = locked ? "Internet est bloqué" : "Non connecté";
        detail = locked ? "Le blocage est actif : connecte un VPN pour aller sur Internet." : app.known.empty() ? "Ajoute le fichier de ton fournisseur ou de ton serveur." : "Ta connexion passe directement par ton fournisseur d'accès.";
    }
    gtk_label_set_text(GTK_LABEL(app.title), title.c_str());
    gtk_label_set_text(GTK_LABEL(app.detail), detail.c_str());
    gtk_label_set_text(GTK_LABEL(app.traffic), app.on ? ("↓ " + bytes(received) + "    ↑ " + bytes(sent) + time_since(values["since"])).c_str() : "");
    gtk_widget_set_visible(app.fastest, !app.on && app.count > 1);
    gtk_button_set_label(GTK_BUTTON(app.connect), app.on ? "Déconnecter" : "Connecter");
    if (!app.busy) {
        gtk_widget_set_sensitive(app.connect, app.on || !app.selected.empty());
        app.updating = true;
        gtk_switch_set_active(GTK_SWITCH(app.lock), locked);
        gtk_switch_set_active(GTK_SWITCH(app.lan), values["lan"] == "1");
        gtk_widget_set_sensitive(app.lan, locked);
        app.updating = false;
    }
}

void refresh()
{
    if (app.polling) return;
    app.polling = true;
    // The network changes less often than the rest.
    if (app.round++ % 5 == 0)
        start({"/usr/bin/nexora-vpn", "trust", "--machine"}, "", [](int code, const std::string &text, const std::string &) { if (code == 0 && !app.busy) show_network(text); });
    start({"/usr/bin/nexora-vpn", "list", "--machine"}, "", [](int code, const std::string &list, const std::string &) {
        if (code == 0 && !app.busy) fill(list);
        start({"/usr/bin/nexora-vpn", "status", "--machine"}, "", [](int status, const std::string &text, const std::string &) {
            app.polling = false;
            if (status == 0) show(text);
        });
    });
}

void press_connect(GtkButton *, gpointer)
{
    if (app.on) act({"down"}, false, "");
    else act({"up", app.selected}, false, "");
}

void select_row(GtkListBox *, GtkListBoxRow *row, gpointer)
{
    if (app.updating || !row) return;
    app.selected = static_cast<Row *>(g_object_get_data(G_OBJECT(row), "row"))->uuid;
    if (!app.busy) gtk_widget_set_sensitive(app.connect, TRUE);
}

bool credentials(std::string &user, std::string &password)
{
    GtkWidget *dialog = gtk_dialog_new_with_buttons("Identifiants du VPN", GTK_WINDOW(app.window), GTK_DIALOG_MODAL, "Annuler", GTK_RESPONSE_CANCEL, "Ajouter", GTK_RESPONSE_OK, nullptr);
    GtkWidget *grid = gtk_grid_new(), *name = gtk_entry_new(), *secret = gtk_entry_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 8);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 12);
    gtk_container_set_border_width(GTK_CONTAINER(grid), 16);
    gtk_entry_set_visibility(GTK_ENTRY(secret), FALSE);
    gtk_entry_set_input_purpose(GTK_ENTRY(secret), GTK_INPUT_PURPOSE_PASSWORD);
    gtk_entry_set_activates_default(GTK_ENTRY(secret), TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);
    gtk_grid_attach(GTK_GRID(grid), label("Nom d'utilisateur", nullptr), 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), name, 1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), label("Mot de passe", nullptr), 0, 1, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), secret, 1, 1, 1, 1);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), grid);
    gtk_widget_show_all(dialog);
    const bool good = gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_OK;
    user = gtk_entry_get_text(GTK_ENTRY(name));
    password = gtk_entry_get_text(GTK_ENTRY(secret));
    gtk_widget_destroy(dialog);
    return good && !user.empty() && !password.empty();
}

void import_files(std::vector<std::string> command)
{
    command.insert(command.begin(), "import");
    act(command, true, "", [command](int code, const std::string &, const std::string &) {
        // 3 means that this VPN wants a user name: ask for it and try again. The password
        // goes through the input, never on the command line where others could read it.
        if (code != 3) return false;
        std::string user, password;
        if (!credentials(user, password)) return true;
        auto again = command;
        again.insert(again.end(), {"--user", user});
        act(again, true, password + "\n");
        return true;
    });
}

void choose_file(GtkButton *, gpointer)
{
    GtkWidget *dialog = gtk_file_chooser_dialog_new("Fichiers de ton VPN", GTK_WINDOW(app.window), GTK_FILE_CHOOSER_ACTION_OPEN, "Annuler", GTK_RESPONSE_CANCEL, "Ajouter", GTK_RESPONSE_ACCEPT, nullptr);
    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "WireGuard (.conf) et OpenVPN (.ovpn)");
    gtk_file_filter_add_pattern(filter, "*.conf");
    gtk_file_filter_add_pattern(filter, "*.ovpn");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dialog), TRUE);
    std::vector<std::string> paths;
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        GSList *names = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(dialog));
        for (GSList *name = names; name; name = name->next) paths.push_back(static_cast<char *>(name->data));
        g_slist_free_full(names, g_free);
    }
    gtk_widget_destroy(dialog);
    if (!paths.empty()) import_files(paths);
}

gboolean change_lock(GtkSwitch *, gboolean wanted, gpointer)
{
    if (app.updating) return FALSE;
    if (wanted && !confirm("Bloquer Internet quand le VPN est coupé ?", "Rien ne sortira vers Internet sans VPN, même après un redémarrage. Tu pourras retirer ce blocage ici.", "Bloquer")) {
        refresh();
        return TRUE;
    }
    if (wanted) act({"protect", "on"}, true, "");
    else act({"protect", "off"}, true, "");
    return TRUE;
}

gboolean change_lan(GtkSwitch *, gboolean wanted, gpointer)
{
    if (app.updating) return FALSE;
    if (wanted) act({"protect", "on", "--lan"}, true, "");
    else act({"protect", "on"}, true, "");
    return TRUE;
}

gboolean change_trust(GtkSwitch *, gboolean wanted, gpointer)
{
    if (app.updating) return FALSE;
    act({"trust", wanted ? "on" : "off"}, true, "");
    return TRUE;
}

void look_for_leaks(GtkButton *, gpointer)
{
    act({"check"}, false, "", [](int code, const std::string &out, const std::string &err) {
        say(code == 0 || code == 6 ? out : err, code == 0 ? GTK_MESSAGE_INFO : GTK_MESSAGE_WARNING);
        return true;
    });
}

void look_for_address(GtkButton *, gpointer)
{
    act({"ip"}, false, "", [](int code, const std::string &out, const std::string &err) {
        say(code == 0 ? "Les sites voient cette adresse : " + out : err, code == 0 ? GTK_MESSAGE_INFO : GTK_MESSAGE_WARNING);
        return true;
    });
}

GtkWidget *option(const char *title, const char *detail, GtkWidget *control, GtkWidget **help = nullptr)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2), *small = label(detail, "dim-label");
    if (help) *help = small;
    gtk_label_set_line_wrap(GTK_LABEL(small), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(small), PANGO_ELLIPSIZE_NONE);
    gtk_box_pack_start(GTK_BOX(names), label(title, nullptr), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(names), small, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), names, TRUE, TRUE, 0);
    gtk_widget_set_valign(control, GTK_ALIGN_CENTER);
    gtk_box_pack_end(GTK_BOX(box), control, FALSE, FALSE, 0);
    return box;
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
    gtk_window_set_default_size(GTK_WINDOW(app.window), 560, 640);
    gtk_window_set_icon_name(GTK_WINDOW(app.window), "org.nexora.vpn");
    GtkWidget *header = gtk_header_bar_new(), *add = gtk_button_new_with_label("Ajouter un VPN");
    gtk_header_bar_set_title(GTK_HEADER_BAR(header), "NEXORA VPN");
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header), TRUE);
    gtk_style_context_add_class(gtk_widget_get_style_context(add), "suggested-action");
    g_signal_connect(add, "clicked", G_CALLBACK(choose_file), nullptr);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), add);
    app.spinner = gtk_spinner_new();
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), app.spinner);
    gtk_window_set_titlebar(GTK_WINDOW(app.window), header);

    GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr), *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_set_border_width(GTK_CONTAINER(page), 18);

    app.bar = gtk_info_bar_new();
    app.message = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(app.message), TRUE);
    gtk_label_set_xalign(GTK_LABEL(app.message), 0);
    gtk_label_set_selectable(GTK_LABEL(app.message), TRUE);
    gtk_container_add(GTK_CONTAINER(gtk_info_bar_get_content_area(GTK_INFO_BAR(app.bar))), app.message);
    gtk_info_bar_set_show_close_button(GTK_INFO_BAR(app.bar), TRUE);
    g_signal_connect(app.bar, "response", G_CALLBACK(+[](GtkInfoBar *bar, int, gpointer) { gtk_widget_hide(GTK_WIDGET(bar)); }), nullptr);

    app.card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_style_context_add_class(gtk_widget_get_style_context(app.card), "nx-card");
    app.title = label("Non connecté", "nx-title");
    app.detail = label("", "nx-detail");
    gtk_label_set_line_wrap(GTK_LABEL(app.detail), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(app.detail), PANGO_ELLIPSIZE_NONE);
    app.traffic = label("", "nx-detail");
    app.connect = gtk_button_new_with_label("Connecter");
    gtk_widget_set_halign(app.connect, GTK_ALIGN_START);
    gtk_style_context_add_class(gtk_widget_get_style_context(app.connect), "nx-connect");
    g_signal_connect(app.connect, "clicked", G_CALLBACK(press_connect), nullptr);
    app.fastest = gtk_button_new_with_label("Le plus rapide");
    gtk_style_context_add_class(gtk_widget_get_style_context(app.fastest), "nx-connect");
    gtk_widget_set_tooltip_text(app.fastest, "Mesure tous tes serveurs, puis connecte le plus proche");
    g_signal_connect(app.fastest, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) { act({"up", "--fastest"}, false, ""); }), nullptr);
    GtkWidget *buttons = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_box_pack_start(GTK_BOX(buttons), app.connect, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(buttons), app.fastest, FALSE, FALSE, 0);
    for (GtkWidget *widget : {app.title, app.detail, app.traffic, buttons}) gtk_box_pack_start(GTK_BOX(app.card), widget, FALSE, FALSE, 0);

    app.list = gtk_list_box_new();
    gtk_style_context_add_class(gtk_widget_get_style_context(app.list), "nx-list");
    gtk_style_context_add_class(gtk_widget_get_style_context(app.list), "frame");
    GtkWidget *empty = label("Aucun VPN pour l'instant.\nNEXORA ne fournit pas de VPN : utilise ton abonnement ou ton serveur.", "dim-label", 0.5F);
    g_object_set(empty, "margin", 18, "justify", GTK_JUSTIFY_CENTER, "wrap", TRUE, "ellipsize", PANGO_ELLIPSIZE_NONE, nullptr);
    gtk_widget_show(empty);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(app.list), empty);
    g_signal_connect(app.list, "row-selected", G_CALLBACK(select_row), nullptr);

    app.settings = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    app.lock = gtk_switch_new();
    app.lan = gtk_switch_new();
    g_signal_connect(app.lock, "state-set", G_CALLBACK(change_lock), nullptr);
    g_signal_connect(app.lan, "state-set", G_CALLBACK(change_lan), nullptr);
    app.trust = gtk_switch_new();
    g_signal_connect(app.trust, "state-set", G_CALLBACK(change_trust), nullptr);
    gtk_box_pack_start(GTK_BOX(app.settings), option("Bloquer Internet sans VPN", "Si le VPN tombe, rien ne sort vers Internet, même après un redémarrage.", app.lock), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(app.settings), option("Garder le réseau local", "Imprimante, box et autres appareils de la maison restent accessibles.", app.lan), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(app.settings), option("Réseau de confiance", "", app.trust, &app.trust_help), FALSE, FALSE, 0);
    GtkWidget *tools = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8), *leaks = gtk_button_new_with_label("Chercher les fuites"), *address = gtk_button_new_with_label("Voir mon adresse publique");
    gtk_widget_set_tooltip_text(address, "Demande ton adresse au site icanhazip.com");
    g_signal_connect(leaks, "clicked", G_CALLBACK(look_for_leaks), nullptr);
    g_signal_connect(address, "clicked", G_CALLBACK(look_for_address), nullptr);
    gtk_box_pack_start(GTK_BOX(tools), leaks, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(tools), address, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(app.settings), tools, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(page), app.card, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), app.bar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), label("Mes VPN", "nx-section"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), app.list, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), label("Protection", "nx-section"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(page), app.settings, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(scroll), page);
    gtk_container_add(GTK_CONTAINER(app.window), scroll);
    gtk_widget_show_all(app.window);
    gtk_widget_hide(app.bar);
    gtk_widget_hide(app.fastest);
    gtk_widget_set_sensitive(app.connect, FALSE);
    refresh();
    g_timeout_add_seconds(2, [](gpointer) -> gboolean {
        if (!app.busy) refresh();
        return G_SOURCE_CONTINUE;
    }, nullptr);
}

}

int main(int argc, char **argv)
{
    g_set_prgname("nexora-vpn-center");
    GtkApplication *application = gtk_application_new("org.nexora.vpn", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate", G_CALLBACK(activate), nullptr);
    const int status = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return status;
}
