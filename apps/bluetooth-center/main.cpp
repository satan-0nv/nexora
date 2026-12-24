#include "common/async.hpp"
#include "common/text.hpp"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <gtk/gtk.h>
#include <map>
#include <memory>
#include <string>
#include <vector>

// Headphones, mice, keyboards and phones. This window talks to BlueZ, the
// Bluetooth service of Linux, and answers its questions about codes. It needs no
// administrator, and nothing of it keeps running once it is closed.

namespace {

const char *const style =
    ".nx-card { border-radius: 14px; padding: 18px 22px; background: linear-gradient(135deg, #26343a, #172126); color: #f2f7f4; }"
    ".nx-card.on { background: linear-gradient(135deg, #1f8f63, #12634a); }"
    ".nx-title { font-size: 1.5em; font-weight: 700; }"
    ".nx-detail { opacity: .85; }"
    ".nx-section { font-weight: 700; margin-top: 4px; }"
    ".nx-list { border-radius: 10px; }"
    ".nx-list row { padding: 8px 10px; }"
    ".nx-code { font-size: 2.4em; font-weight: 700; letter-spacing: 6px; }";

constexpr const char *agent_path = "/org/nexora/bluetooth";

struct Device {
    std::string path, name, icon;
    bool paired = false, connected = false, named = false;
    int battery = -1;
};

struct App {
    GtkWidget *window = nullptr, *card = nullptr, *title = nullptr, *detail = nullptr, *power = nullptr, *bar = nullptr, *message = nullptr, *body = nullptr;
    GtkWidget *mine = nullptr, *near = nullptr, *spinner = nullptr, *visible = nullptr, *nameless = nullptr, *start_service = nullptr;
    GDBusConnection *bus = nullptr;
    GDBusObjectManager *manager = nullptr;
    std::string adapter, known;
    // What is going on with a device, in words: "Connexion…".
    std::map<std::string, std::string> doing;
    // The place in the list where a device was first seen: a list that is sorted
    // again at each signal would move under the mouse.
    std::map<std::string, int> order;
    bool updating = false;
    guint later = 0;
    gint64 searched = 0;
    // The question on screen, and the call of BlueZ that waits for its answer.
    GtkWidget *question = nullptr;
    GDBusMethodInvocation *asked = nullptr;
};

App app;

void refresh();
void refresh_soon()
{
    if (app.later) return;
    app.later = g_timeout_add(150, +[](gpointer) -> gboolean {
        app.later = 0;
        refresh();
        return G_SOURCE_REMOVE;
    }, nullptr);
}

void say(const std::string &text, GtkMessageType type = GTK_MESSAGE_ERROR)
{
    gtk_info_bar_set_message_type(GTK_INFO_BAR(app.bar), type);
    gtk_label_set_text(GTK_LABEL(app.message), text.c_str());
    gtk_widget_set_visible(app.bar, !text.empty());
}

// --- BlueZ

GDBusProxy *part(const std::string &path, const char *interface)
{
    if (!app.manager || path.empty()) return nullptr;
    GDBusInterface *found = g_dbus_object_manager_get_interface(app.manager, path.c_str(), interface);
    return found ? G_DBUS_PROXY(found) : nullptr;
}

GVariant *value(GDBusProxy *proxy, const char *name, const GVariantType *type)
{
    GVariant *found = proxy ? g_dbus_proxy_get_cached_property(proxy, name) : nullptr;
    if (found && !g_variant_is_of_type(found, type)) {
        g_variant_unref(found);
        found = nullptr;
    }
    return found;
}

bool flag(GDBusProxy *proxy, const char *name)
{
    GVariant *found = value(proxy, name, G_VARIANT_TYPE_BOOLEAN);
    const bool result = found && g_variant_get_boolean(found);
    if (found) g_variant_unref(found);
    return result;
}

std::string words(GDBusProxy *proxy, const char *name)
{
    GVariant *found = value(proxy, name, G_VARIANT_TYPE_STRING);
    const std::string result = found ? g_variant_get_string(found, nullptr) : "";
    if (found) g_variant_unref(found);
    return result;
}

std::string name_of(const std::string &path)
{
    GDBusProxy *device = part(path, "org.bluez.Device1");
    const std::string name = words(device, "Alias");
    if (device) g_object_unref(device);
    return name.empty() ? "Cet appareil" : name;
}

std::string explain(const GError *error)
{
    char *remote = g_dbus_error_get_remote_error(error);
    const std::string name = remote ? remote : "", text = error->message;
    g_free(remote);
    const auto ends = [&](const char *end) { return name.size() > std::string(end).size() && name.compare(name.size() - std::string(end).size(), std::string::npos, end) == 0; };
    if (ends("AuthenticationFailed") || ends("AuthenticationRejected")) return "Le code n'est pas le bon, ou l'appareil a refusé.";
    if (ends("AuthenticationCanceled")) return "Association annulée.";
    if (ends("AuthenticationTimeout")) return "Personne n'a répondu à temps. Remets l'appareil en mode association, puis réessaie.";
    if (ends("ConnectionAttemptFailed") || text.find("page-timeout") != std::string::npos || text.find("host-down") != std::string::npos || text.find("Host is down") != std::string::npos)
        return "L'appareil ne répond pas. Rapproche-le, vérifie qu'il est allumé et en mode association.";
    if (text.find("profile-unavailable") != std::string::npos) return "Connecté, mais ce PC ne sait pas utiliser cet appareil.";
    if (ends("NotReady")) return "Le Bluetooth est éteint.";
    if (ends("InProgress")) return "Une autre action est déjà en cours.";
    if (ends("AlreadyExists")) return "Cet appareil est déjà associé.";
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT) || ends("NoReply")) return "L'appareil n'a pas répondu.";
    return "L'action a échoué : " + text;
}

using After = std::function<void(const GError *)>;

// Calls BlueZ without freezing the window: a device can take a minute to answer.
void ask(const std::string &path, const char *interface, const char *method, GVariant *parameters, After after)
{
    g_dbus_connection_call(app.bus, "org.bluez", path.c_str(), interface, method, parameters, nullptr, G_DBUS_CALL_FLAGS_NONE, 120000, nullptr,
        +[](GObject *source, GAsyncResult *result, gpointer data) {
            const std::unique_ptr<After> then(static_cast<After *>(data));
            GError *error = nullptr;
            GVariant *answer = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
            if (answer) g_variant_unref(answer);
            if (*then) (*then)(error);
            g_clear_error(&error);
            refresh_soon();
        }, new After(std::move(after)));
}

void change(const std::string &path, const char *interface, const char *name, GVariant *wanted, After after)
{
    ask(path, "org.freedesktop.DBus.Properties", "Set", g_variant_new("(ssv)", interface, name, wanted), std::move(after));
}

After tell = [](const GError *error) { if (error) say(explain(error)); };

// --- The questions of BlueZ

void close_question(const char *why)
{
    if (app.asked) {
        g_dbus_method_invocation_return_dbus_error(app.asked, "org.bluez.Error.Canceled", why);
        app.asked = nullptr;
    }
    if (app.question) gtk_widget_destroy(app.question);
    app.question = nullptr;
}

GtkWidget *open_question(const std::string &text, const std::string &code, const char *no, const char *yes)
{
    close_question("Another question");
    GtkWidget *dialog = gtk_dialog_new_with_buttons("Bluetooth", GTK_WINDOW(app.window), static_cast<GtkDialogFlags>(GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT), no, GTK_RESPONSE_CANCEL, nullptr);
    if (yes) {
        GtkWidget *button = gtk_dialog_add_button(GTK_DIALOG(dialog), yes, GTK_RESPONSE_OK);
        gtk_style_context_add_class(gtk_widget_get_style_context(button), "suggested-action");
        gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_OK);
    }
    GtkWidget *box = gtk_dialog_get_content_area(GTK_DIALOG(dialog)), *line = gtk_label_new(text.c_str());
    g_object_set(line, "wrap", TRUE, "max-width-chars", 44, "margin", 16, "justify", GTK_JUSTIFY_CENTER, nullptr);
    gtk_box_pack_start(GTK_BOX(box), line, FALSE, FALSE, 0);
    if (!code.empty()) {
        GtkWidget *shown = gtk_label_new(code.c_str());
        gtk_style_context_add_class(gtk_widget_get_style_context(shown), "nx-code");
        g_object_set(shown, "margin-bottom", 16, "selectable", FALSE, nullptr);
        gtk_box_pack_start(GTK_BOX(box), shown, FALSE, FALSE, 0);
    }
    app.question = dialog;
    return dialog;
}

std::string six(guint32 code)
{
    char text[16];
    g_snprintf(text, sizeof text, "%06u", code);
    return text;
}

// "kind" says what BlueZ waits for: y yes or no, p a code with letters, k a number.
void question(GDBusMethodInvocation *call, const std::string &text, const std::string &code, char kind, const char *yes)
{
    GtkWidget *dialog = open_question(text, code, "Refuser", yes), *entry = nullptr;
    app.asked = call;
    if (kind != 'y') {
        entry = gtk_entry_new();
        gtk_entry_set_max_length(GTK_ENTRY(entry), kind == 'p' ? 16 : 6);
        gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
        gtk_widget_set_halign(entry, GTK_ALIGN_CENTER);
        g_object_set(entry, "margin-bottom", 16, nullptr);
        atk_object_set_name(gtk_widget_get_accessible(entry), "Code");
        gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), entry, FALSE, FALSE, 0);
    }
    g_object_set_data(G_OBJECT(dialog), "entry", entry);
    g_object_set_data(G_OBJECT(dialog), "kind", GINT_TO_POINTER(static_cast<int>(kind)));
    g_signal_connect(dialog, "response", G_CALLBACK(+[](GtkDialog *box, int answer, gpointer) {
        auto *typed = static_cast<GtkWidget *>(g_object_get_data(G_OBJECT(box), "entry"));
        const int what = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(box), "kind"));
        const std::string text = typed ? nexora::trim(gtk_entry_get_text(GTK_ENTRY(typed))) : "";
        long number = 0;
        if (answer == GTK_RESPONSE_OK && ((what == 'p' && text.empty()) || (what == 'k' && !nexora::number(text, 0, 999999, number)))) {
            gtk_widget_grab_focus(typed);
            return;
        }
        GDBusMethodInvocation *waiting = app.asked;
        app.asked = nullptr;
        app.question = nullptr;
        gtk_widget_destroy(GTK_WIDGET(box));
        if (!waiting) return;
        if (answer != GTK_RESPONSE_OK) g_dbus_method_invocation_return_dbus_error(waiting, "org.bluez.Error.Rejected", "Refused");
        else if (what == 'p') g_dbus_method_invocation_return_value(waiting, g_variant_new("(s)", text.c_str()));
        else if (what == 'k') g_dbus_method_invocation_return_value(waiting, g_variant_new("(u)", static_cast<guint32>(number)));
        else g_dbus_method_invocation_return_value(waiting, nullptr);
    }), nullptr);
    gtk_widget_show_all(dialog);
}

// A code to type on the other device. Nothing to answer: it closes by itself.
void show_code(const std::string &path, const std::string &code)
{
    GtkWidget *dialog = open_question("Tape ce code sur « " + name_of(path) + " », puis la touche Entrée.", code, "Annuler", nullptr);
    g_object_set_data_full(G_OBJECT(dialog), "device", g_strdup(path.c_str()), g_free);
    g_signal_connect(dialog, "response", G_CALLBACK(+[](GtkDialog *box, int, gpointer) {
        const std::string device = static_cast<const char *>(g_object_get_data(G_OBJECT(box), "device"));
        app.question = nullptr;
        gtk_widget_destroy(GTK_WIDGET(box));
        ask(device, "org.bluez.Device1", "CancelPairing", nullptr, {});
    }), nullptr);
    gtk_widget_show_all(dialog);
}

void agent(GDBusConnection *, const char *, const char *, const char *, const char *method, GVariant *parameters, GDBusMethodInvocation *call, gpointer)
{
    const std::string what = method;
    if (what == "Release" || what == "Cancel") {
        close_question("Cancelled");
        return g_dbus_method_invocation_return_value(call, nullptr);
    }
    const char *path = nullptr;
    g_variant_get_child(parameters, 0, "&o", &path);
    const std::string device = path, name = "« " + name_of(device) + " »";
    gtk_window_present(GTK_WINDOW(app.window));
    if (what == "RequestConfirmation") {
        guint32 code = 0;
        g_variant_get_child(parameters, 1, "u", &code);
        return question(call, "Est-ce que " + name + " affiche le même code ?", six(code), 'y', "Oui, c'est le même");
    }
    if (what == "RequestAuthorization") return question(call, name + " veut s'associer à ce PC. Accepte seulement si c'est toi qui l'as demandé.", "", 'y', "Associer");
    if (what == "RequestPinCode") return question(call, "Code de " + name + ". Il est souvent écrit dans la notice : 0000 ou 1234.", "", 'p', "Associer");
    if (what == "RequestPasskey") return question(call, "Écris le nombre affiché par " + name + ".", "", 'k', "Associer");
    if (what == "AuthorizeService") {
        GDBusProxy *proxy = part(device, "org.bluez.Device1");
        const bool paired = flag(proxy, "Paired");
        if (proxy) g_object_unref(proxy);
        if (paired) return g_dbus_method_invocation_return_value(call, nullptr);
        return question(call, name + " veut se connecter à ce PC.", "", 'y', "Autoriser");
    }
    if (what == "DisplayPasskey") {
        guint32 code = 0;
        guint16 typed = 0;
        g_variant_get_child(parameters, 1, "u", &code);
        g_variant_get_child(parameters, 2, "q", &typed);
        // It is sent again at each key pressed on the other keyboard.
        if (typed == 0 || !app.question) show_code(device, six(code));
        return g_dbus_method_invocation_return_value(call, nullptr);
    }
    if (what == "DisplayPinCode") {
        const char *code = nullptr;
        g_variant_get_child(parameters, 1, "&s", &code);
        show_code(device, code);
        return g_dbus_method_invocation_return_value(call, nullptr);
    }
    g_dbus_method_invocation_return_dbus_error(call, "org.bluez.Error.Rejected", "Unknown");
}

constexpr const char *agent_interface =
    "<node><interface name='org.bluez.Agent1'>"
    "<method name='Release'/><method name='Cancel'/>"
    "<method name='RequestPinCode'><arg type='o' direction='in'/><arg type='s' direction='out'/></method>"
    "<method name='DisplayPinCode'><arg type='o' direction='in'/><arg type='s' direction='in'/></method>"
    "<method name='RequestPasskey'><arg type='o' direction='in'/><arg type='u' direction='out'/></method>"
    "<method name='DisplayPasskey'><arg type='o' direction='in'/><arg type='u' direction='in'/><arg type='q' direction='in'/></method>"
    "<method name='RequestConfirmation'><arg type='o' direction='in'/><arg type='u' direction='in'/></method>"
    "<method name='RequestAuthorization'><arg type='o' direction='in'/></method>"
    "<method name='AuthorizeService'><arg type='o' direction='in'/><arg type='s' direction='in'/></method>"
    "</interface></node>";

// --- Actions

void done(const std::string &path)
{
    app.doing.erase(path);
    app.known.clear();
    refresh_soon();
}

// Many adapters cannot search and connect at the same time: the connection then takes
// twenty seconds, or fails. The search starts again once nothing else is going on.
void after_the_search(std::function<void()> next)
{
    ask(app.adapter, "org.bluez.Adapter1", "StopDiscovery", nullptr, [next = std::move(next)](const GError *) { next(); });
}

void connect_device(const std::string &path)
{
    app.doing[path] = "Connexion…";
    refresh_soon();
    after_the_search([path] {
        ask(path, "org.bluez.Device1", "Connect", nullptr, [path](const GError *error) {
            if (error) say(explain(error));
            done(path);
        });
    });
}

void pair_device(const std::string &path)
{
    app.doing[path] = "Association…";
    say("");
    refresh_soon();
    after_the_search([path] {
        ask(path, "org.bluez.Device1", "Pair", nullptr, [path](const GError *error) {
            close_question("Finished");
            if (error) {
                say(explain(error));
                return done(path);
            }
            // Without this, a mouse or a headset asks again each time it comes back.
            change(path, "org.bluez.Device1", "Trusted", g_variant_new_boolean(TRUE), {});
            connect_device(path);
        });
    });
}

void press(GtkButton *button, gpointer data)
{
    const std::string path = static_cast<const char *>(data), what = static_cast<const char *>(g_object_get_data(G_OBJECT(button), "action"));
    say("");
    if (what == "pair") pair_device(path);
    else if (what == "connect") connect_device(path);
    else if (what == "disconnect") {
        app.doing[path] = "Déconnexion…";
        ask(path, "org.bluez.Device1", "Disconnect", nullptr, [path](const GError *error) { if (error) say(explain(error)); done(path); });
    } else if (what == "cancel") ask(path, "org.bluez.Device1", "CancelPairing", nullptr, {});
    else if (what == "forget") {
        GtkWidget *dialog = gtk_message_dialog_new(GTK_WINDOW(app.window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "Oublier « %s » ?", name_of(path).c_str());
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog), "%s", "Il faudra l'associer de nouveau pour s'en servir.");
        gtk_dialog_add_buttons(GTK_DIALOG(dialog), "Annuler", GTK_RESPONSE_CANCEL, "Oublier", GTK_RESPONSE_OK, nullptr);
        const int answer = gtk_dialog_run(GTK_DIALOG(dialog));
        gtk_widget_destroy(dialog);
        if (answer == GTK_RESPONSE_OK) ask(app.adapter, "org.bluez.Adapter1", "RemoveDevice", g_variant_new("(o)", path.c_str()), tell);
    }
    refresh_soon();
}

gboolean change_power(GtkSwitch *, gboolean on, gpointer)
{
    if (app.updating || app.adapter.empty()) return FALSE;
    say("");
    const std::string adapter = app.adapter;
    const auto set = [adapter, on] {
        change(adapter, "org.bluez.Adapter1", "Powered", g_variant_new_boolean(on), [on](const GError *error) {
            if (error) say(on ? "Le Bluetooth ne s'allume pas. Il est peut-être bloqué par une touche du clavier ou le mode avion." : explain(error));
        });
    };
    // The plane mode of a laptop blocks the radio before BlueZ can turn it on.
    if (on) nexora::start({"rfkill", "unblock", "bluetooth"}, "", [set](int, const std::string &, const std::string &) { set(); });
    else set();
    return FALSE;
}

gboolean change_visible(GtkSwitch *, gboolean on, gpointer)
{
    if (!app.updating && !app.adapter.empty()) change(app.adapter, "org.bluez.Adapter1", "Discoverable", g_variant_new_boolean(on), tell);
    return FALSE;
}

// --- The window

GtkWidget *label(const std::string &text, const char *name)
{
    GtkWidget *widget = gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(widget), 0);
    gtk_label_set_ellipsize(GTK_LABEL(widget), PANGO_ELLIPSIZE_END);
    if (name) gtk_style_context_add_class(gtk_widget_get_style_context(widget), name);
    return widget;
}

GtkWidget *button(const Device &device, const char *text, const char *action)
{
    GtkWidget *widget = gtk_button_new_with_label(text);
    gtk_widget_set_valign(widget, GTK_ALIGN_CENTER);
    // The screen reader says which device: "Connecter" alone means nothing.
    atk_object_set_name(gtk_widget_get_accessible(widget), (std::string(text) + " " + device.name).c_str());
    g_object_set_data(G_OBJECT(widget), "action", const_cast<char *>(action));
    g_signal_connect_data(widget, "clicked", G_CALLBACK(press), g_strdup(device.path.c_str()), +[](gpointer data, GClosure *) { g_free(data); }, static_cast<GConnectFlags>(0));
    return widget;
}

void add_row(GtkWidget *list, const Device &device)
{
    GtkWidget *row = gtk_list_box_row_new(), *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    GIcon *icon = g_themed_icon_new((device.icon.empty() ? "bluetooth" : device.icon).c_str());
    g_themed_icon_append_name(G_THEMED_ICON(icon), "bluetooth-symbolic");
    gtk_box_pack_start(GTK_BOX(box), gtk_image_new_from_gicon(icon, GTK_ICON_SIZE_DND), FALSE, FALSE, 0);
    g_object_unref(icon);
    const auto doing = app.doing.find(device.path);
    std::string state = doing != app.doing.end() ? doing->second : device.connected ? "Connecté" : device.paired ? "Non connecté" : "";
    if (device.connected && device.battery >= 0) state += "  •  Batterie " + std::to_string(device.battery) + " %";
    gtk_box_pack_start(GTK_BOX(names), label(device.name, nullptr), FALSE, FALSE, 0);
    if (!state.empty()) gtk_box_pack_start(GTK_BOX(names), label(state, "dim-label"), FALSE, FALSE, 0);
    gtk_widget_set_valign(names, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(box), names, TRUE, TRUE, 0);
    const bool mine = device.paired || device.connected;
    if (doing != app.doing.end()) {
        if (doing->second == "Association…") gtk_box_pack_end(GTK_BOX(box), button(device, "Annuler", "cancel"), FALSE, FALSE, 0);
    } else if (mine) {
        gtk_box_pack_end(GTK_BOX(box), button(device, "Oublier", "forget"), FALSE, FALSE, 0);
        gtk_box_pack_end(GTK_BOX(box), device.connected ? button(device, "Déconnecter", "disconnect") : button(device, "Connecter", "connect"), FALSE, FALSE, 0);
    } else gtk_box_pack_end(GTK_BOX(box), button(device, "Associer", "pair"), FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(row), box);
    gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
    gtk_widget_show_all(row);
    gtk_container_add(GTK_CONTAINER(list), row);
}

std::vector<Device> read_devices()
{
    std::vector<Device> result;
    const bool all = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(app.nameless));
    GList *objects = app.manager ? g_dbus_object_manager_get_objects(app.manager) : nullptr;
    for (GList *item = objects; item; item = item->next) {
        const std::string path = g_dbus_object_get_object_path(G_DBUS_OBJECT(item->data));
        GDBusProxy *proxy = path.rfind(app.adapter + "/", 0) == 0 ? part(path, "org.bluez.Device1") : nullptr;
        if (!proxy) continue;
        Device device;
        device.path = path;
        device.name = words(proxy, "Alias");
        device.icon = words(proxy, "Icon");
        device.named = !words(proxy, "Name").empty();
        device.paired = flag(proxy, "Paired");
        device.connected = flag(proxy, "Connected");
        g_object_unref(proxy);
        if (GDBusProxy *battery = part(path, "org.bluez.Battery1")) {
            if (GVariant *level = value(battery, "Percentage", G_VARIANT_TYPE_BYTE)) {
                device.battery = g_variant_get_byte(level);
                g_variant_unref(level);
            }
            g_object_unref(battery);
        }
        app.order.try_emplace(path, static_cast<int>(app.order.size()));
        if (device.named || all || device.paired || device.connected) result.push_back(std::move(device));
    }
    g_list_free_full(objects, g_object_unref);
    std::sort(result.begin(), result.end(), [](const Device &a, const Device &b) { return app.order[a.path] < app.order[b.path]; });
    return result;
}

std::string find_adapter()
{
    std::string best;
    GList *objects = app.manager ? g_dbus_object_manager_get_objects(app.manager) : nullptr;
    for (GList *item = objects; item; item = item->next) {
        const std::string path = g_dbus_object_get_object_path(G_DBUS_OBJECT(item->data));
        GDBusProxy *proxy = part(path, "org.bluez.Adapter1");
        if (!proxy) continue;
        // A PC with a dongle has two of them: the one that is on wins.
        if (best.empty() || flag(proxy, "Powered") || (path < best && path == app.adapter)) best = path;
        g_object_unref(proxy);
    }
    g_list_free_full(objects, g_object_unref);
    return best;
}

bool hardware()
{
    std::error_code problem;
    for (const auto &item : std::filesystem::directory_iterator("/sys/class/bluetooth", problem))
        if (item.path().filename().string().rfind("hci", 0) == 0) return true;
    return false;
}

void refresh()
{
    app.adapter = find_adapter();
    GDBusProxy *adapter = part(app.adapter, "org.bluez.Adapter1");
    const bool on = flag(adapter, "Powered"), here = hardware();
    app.updating = true;
    gtk_widget_set_sensitive(app.power, adapter != nullptr);
    gtk_switch_set_active(GTK_SWITCH(app.power), on);
    gtk_switch_set_active(GTK_SWITCH(app.visible), flag(adapter, "Discoverable"));
    app.updating = false;
    gtk_widget_set_visible(app.body, on);
    gtk_widget_set_visible(app.start_service, !adapter && here);
    GtkStyleContext *context = gtk_widget_get_style_context(app.card);
    on ? gtk_style_context_add_class(context, "on") : gtk_style_context_remove_class(context, "on");
    gtk_label_set_text(GTK_LABEL(app.title), on ? "Bluetooth allumé" : adapter ? "Bluetooth éteint" : here ? "Le service Bluetooth est arrêté" : "Pas de Bluetooth sur ce PC");
    const std::string detail = on ? "Mets ton appareil en mode association : il apparaît plus bas." : adapter ? "Allume-le pour utiliser une souris, un casque ou une manette."
        : here ? "" : "Aucun adaptateur trouvé. S'il y en a un, regarde dans le BIOS s'il est activé. Une petite clé USB Bluetooth marche aussi.";
    gtk_label_set_text(GTK_LABEL(app.detail), detail.c_str());
    gtk_widget_set_visible(app.detail, !detail.empty());

    // It stops by itself when this window closes, or when the Bluetooth is turned off.
    const bool searching = flag(adapter, "Discovering");
    searching ? gtk_spinner_start(GTK_SPINNER(app.spinner)) : gtk_spinner_stop(GTK_SPINNER(app.spinner));
    if (on && !searching && app.doing.empty() && g_get_monotonic_time() - app.searched > 5 * G_USEC_PER_SEC) {
        app.searched = g_get_monotonic_time();
        ask(app.adapter, "org.bluez.Adapter1", "StartDiscovery", nullptr, {});
    }
    if (adapter) g_object_unref(adapter);

    std::string now = on ? "on" : "off";
    const std::vector<Device> devices = on ? read_devices() : std::vector<Device>();
    for (const auto &device : devices) {
        const auto doing = app.doing.find(device.path);
        now += "\n" + device.path + "\t" + device.name + "\t" + device.icon + "\t" + std::to_string(device.paired) + std::to_string(device.connected) + "\t" + std::to_string(device.battery) + "\t" + (doing == app.doing.end() ? "" : doing->second);
    }
    if (now == app.known) return;
    app.known = now;
    for (GtkWidget *list : {app.mine, app.near}) gtk_container_foreach(GTK_CONTAINER(list), [](GtkWidget *child, gpointer) { gtk_widget_destroy(child); }, nullptr);
    for (const auto &device : devices) add_row(device.paired || device.connected ? app.mine : app.near, device);
}

// The service may arrive after this window: its objects come with it.
void open_manager()
{
    g_dbus_object_manager_client_new(app.bus, G_DBUS_OBJECT_MANAGER_CLIENT_FLAGS_NONE, "org.bluez", "/", nullptr, nullptr, nullptr, nullptr,
        +[](GObject *, GAsyncResult *result, gpointer) {
            app.manager = g_dbus_object_manager_client_new_finish(result, nullptr);
            if (app.manager) {
                for (const char *signal : {"object-added", "object-removed"}) g_signal_connect(app.manager, signal, G_CALLBACK(+[](GDBusObjectManager *, GDBusObject *, gpointer) { refresh_soon(); }), nullptr);
                for (const char *signal : {"interface-added", "interface-removed"})
                    g_signal_connect(app.manager, signal, G_CALLBACK(+[](GDBusObjectManager *, GDBusObject *, GDBusInterface *, gpointer) { refresh_soon(); }), nullptr);
                g_signal_connect(app.manager, "interface-proxy-properties-changed",
                    G_CALLBACK(+[](GDBusObjectManagerClient *, GDBusObjectProxy *, GDBusProxy *, GVariant *, const char *const *, gpointer) { refresh_soon(); }), nullptr);
            }
            refresh_soon();
        }, nullptr);
}

void register_agent()
{
    ask("/org/bluez", "org.bluez.AgentManager1", "RegisterAgent", g_variant_new("(os)", agent_path, "KeyboardDisplay"), [](const GError *error) {
        if (!error) ask("/org/bluez", "org.bluez.AgentManager1", "RequestDefaultAgent", g_variant_new("(o)", agent_path), {});
    });
}

GtkWidget *option(const char *title, const char *detail, GtkWidget *control)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2), *small = label(detail, "dim-label");
    gtk_label_set_line_wrap(GTK_LABEL(small), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(small), PANGO_ELLIPSIZE_NONE);
    gtk_box_pack_start(GTK_BOX(names), label(title, nullptr), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(names), small, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), names, TRUE, TRUE, 0);
    atk_object_set_name(gtk_widget_get_accessible(control), title);
    gtk_widget_set_valign(control, GTK_ALIGN_CENTER);
    gtk_box_pack_end(GTK_BOX(box), control, FALSE, FALSE, 0);
    return box;
}

GtkWidget *list(const char *empty)
{
    GtkWidget *box = gtk_list_box_new(), *text = label(empty, "dim-label");
    gtk_list_box_set_selection_mode(GTK_LIST_BOX(box), GTK_SELECTION_NONE);
    gtk_style_context_add_class(gtk_widget_get_style_context(box), "nx-list");
    gtk_style_context_add_class(gtk_widget_get_style_context(box), "frame");
    g_object_set(text, "margin", 14, "wrap", TRUE, "ellipsize", PANGO_ELLIPSIZE_NONE, nullptr);
    gtk_widget_show(text);
    gtk_list_box_set_placeholder(GTK_LIST_BOX(box), text);
    return box;
}

void activate(GtkApplication *application, gpointer)
{
    if (app.window) return gtk_window_present(GTK_WINDOW(app.window));
    GtkCssProvider *provider = gtk_css_provider_new();
    gtk_css_provider_load_from_data(provider, style, -1, nullptr);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(provider);

    app.window = gtk_application_window_new(application);
    gtk_window_set_title(GTK_WINDOW(app.window), "Bluetooth");
    gtk_window_set_default_size(GTK_WINDOW(app.window), 540, 600);
    gtk_window_set_icon_name(GTK_WINDOW(app.window), "bluetooth");
    GtkWidget *header = gtk_header_bar_new();
    gtk_header_bar_set_title(GTK_HEADER_BAR(header), "Bluetooth");
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header), TRUE);
    gtk_window_set_titlebar(GTK_WINDOW(app.window), header);

    GtkWidget *scroll = gtk_scrolled_window_new(nullptr, nullptr), *page = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_container_set_border_width(GTK_CONTAINER(page), 18);

    app.bar = gtk_info_bar_new();
    app.message = gtk_label_new("");
    gtk_label_set_line_wrap(GTK_LABEL(app.message), TRUE);
    gtk_label_set_xalign(GTK_LABEL(app.message), 0);
    gtk_container_add(GTK_CONTAINER(gtk_info_bar_get_content_area(GTK_INFO_BAR(app.bar))), app.message);
    gtk_info_bar_set_show_close_button(GTK_INFO_BAR(app.bar), TRUE);
    g_signal_connect(app.bar, "response", G_CALLBACK(+[](GtkInfoBar *bar, int, gpointer) { gtk_widget_hide(GTK_WIDGET(bar)); }), nullptr);

    app.card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_style_context_add_class(gtk_widget_get_style_context(app.card), "nx-card");
    GtkWidget *names = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    app.title = label("", "nx-title");
    app.detail = label("", "nx-detail");
    gtk_label_set_line_wrap(GTK_LABEL(app.detail), TRUE);
    gtk_label_set_ellipsize(GTK_LABEL(app.detail), PANGO_ELLIPSIZE_NONE);
    app.start_service = gtk_button_new_with_label("Démarrer le service");
    gtk_widget_set_halign(app.start_service, GTK_ALIGN_START);
    g_signal_connect(app.start_service, "clicked", G_CALLBACK(+[](GtkButton *, gpointer) {
        nexora::start({"pkexec", "/usr/bin/systemctl", "enable", "--now", "bluetooth.service"}, "", [](int code, const std::string &, const std::string &) {
            if (code != 0) say("Le service n'a pas démarré.");
            refresh_soon();
        });
    }), nullptr);
    for (GtkWidget *widget : {app.title, app.detail, app.start_service}) gtk_box_pack_start(GTK_BOX(names), widget, FALSE, FALSE, 0);
    app.power = gtk_switch_new();
    gtk_widget_set_valign(app.power, GTK_ALIGN_CENTER);
    atk_object_set_name(gtk_widget_get_accessible(app.power), "Bluetooth");
    g_signal_connect(app.power, "state-set", G_CALLBACK(change_power), nullptr);
    gtk_box_pack_start(GTK_BOX(app.card), names, TRUE, TRUE, 0);
    gtk_box_pack_end(GTK_BOX(app.card), app.power, FALSE, FALSE, 0);

    app.body = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    app.mine = list("Aucun appareil associé pour l'instant.");
    app.near = list("Recherche en cours. Un casque ou une manette se met en mode association en gardant son bouton appuyé quelques secondes.");
    GtkWidget *around = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    app.spinner = gtk_spinner_new();
    gtk_box_pack_start(GTK_BOX(around), label("À proximité", "nx-section"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(around), app.spinner, FALSE, FALSE, 0);
    app.nameless = gtk_check_button_new_with_label("Montrer aussi ceux qui n'ont pas de nom");
    g_signal_connect(app.nameless, "toggled", G_CALLBACK(+[](GtkToggleButton *, gpointer) { refresh_soon(); }), nullptr);
    app.visible = gtk_switch_new();
    g_signal_connect(app.visible, "state-set", G_CALLBACK(change_visible), nullptr);
    for (GtkWidget *widget : {label("Mes appareils", "nx-section"), app.mine, around, app.near, app.nameless, option("Visible par les autres appareils", "Pendant 3 minutes, pour associer ce PC depuis un téléphone.", app.visible)})
        gtk_box_pack_start(GTK_BOX(app.body), widget, FALSE, FALSE, 0);

    for (GtkWidget *widget : {app.card, app.bar, app.body}) gtk_box_pack_start(GTK_BOX(page), widget, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(scroll), page);
    gtk_container_add(GTK_CONTAINER(app.window), scroll);
    gtk_widget_show_all(app.window);
    gtk_widget_hide(app.bar);
    refresh();

    GDBusNodeInfo *node = g_dbus_node_info_new_for_xml(agent_interface, nullptr);
    static const GDBusInterfaceVTable table = {agent, nullptr, nullptr, {}};
    g_dbus_connection_register_object(app.bus, agent_path, node->interfaces[0], &table, nullptr, nullptr, nullptr);
    g_dbus_node_info_unref(node);
    open_manager();
    // The service starts again after a sleep or an update: it forgot us.
    g_bus_watch_name_on_connection(app.bus, "org.bluez", G_BUS_NAME_WATCHER_FLAGS_AUTO_START,
        +[](GDBusConnection *, const char *, const char *, gpointer) { register_agent(); refresh_soon(); },
        +[](GDBusConnection *, const char *, gpointer) { app.doing.clear(); close_question("The service stopped"); refresh_soon(); }, nullptr, nullptr);
    g_timeout_add_seconds(3, +[](gpointer) -> gboolean { refresh_soon(); return G_SOURCE_CONTINUE; }, nullptr);
}

}

int main(int argc, char **argv)
{
    g_set_prgname("nexora-bluetooth-center");
    GError *error = nullptr;
    app.bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
    if (!app.bus) {
        g_printerr("%s\n", error->message);
        return 1;
    }
    GtkApplication *application = gtk_application_new("org.nexora.bluetooth", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(application, "activate", G_CALLBACK(activate), nullptr);
    const int status = g_application_run(G_APPLICATION(application), argc, argv);
    g_object_unref(application);
    return status;
}
