#include "common/process.hpp"
#include "common/text.hpp"
#include "security/alerts.hpp"

#include <csignal>
#include <deque>
#include <gio/gio.h>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <sys/prctl.h>
#include <utility>

namespace nexora::security {

namespace {

struct Watch {
    GMainLoop *loop = nullptr;
    GDBusConnection *bus = nullptr;
    GSubprocess *journal = nullptr;
    GDataInputStream *input = nullptr;
    Watcher watcher;
    std::set<guint32> shown;
    std::map<guint32, std::string> about;
    std::map<std::string, std::deque<gint64>> recent;
};

Watch state;

void notify(const Alert &alert)
{
    if (!alerts_enabled()) return;
    // A device that connects a hundred times must not cover the screen, nor hide
    // an alert of another kind. The history still has everything.
    const gint64 now = g_get_monotonic_time();
    auto &recent = state.recent[alert.id];
    while (!recent.empty() && now - recent.front() > 60 * G_USEC_PER_SEC) recent.pop_front();
    if (recent.size() >= 3) return;
    recent.push_back(now);

    char *body = g_markup_escape_text(alert.text.c_str(), -1);
    GVariantBuilder actions, hints;
    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    g_variant_builder_add(&actions, "s", "default");
    g_variant_builder_add(&actions, "s", "Ouvrir");
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "urgency", g_variant_new_byte(alert.level == Level::critical ? 2 : 1));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("org.nexora.security"));
    g_dbus_connection_call(state.bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
        g_variant_new("(susssasa{sv}i)", "NEXORA Security", 0u, "org.nexora.security", alert.title.c_str(), body, &actions, &hints, -1),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
        +[](GObject *source, GAsyncResult *result, gpointer data) {
            const std::unique_ptr<std::string> what(static_cast<std::string *>(data));
            GError *error = nullptr;
            GVariant *answer = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
            if (!answer) {
                std::cerr << "Alerte non affichée : " << error->message << '\n';
                g_error_free(error);
                return;
            }
            guint32 id = 0;
            g_variant_get(answer, "(u)", &id);
            g_variant_unref(answer);
            state.shown.insert(id);
            state.about[id] = *what;
        }, new std::string(alert.id));
    g_free(body);
}

void clicked(GDBusConnection *, const char *, const char *, const char *, const char *, GVariant *values, gpointer)
{
    if (!g_variant_is_of_type(values, G_VARIANT_TYPE("(us)"))) return;
    guint32 id = 0;
    g_variant_get(values, "(u&s)", &id, nullptr);
    if (!state.shown.count(id)) return;
    const std::string what = state.about[id];
    GSubprocess *window = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, nullptr, what == "vpn" ? "/usr/bin/nexora-vpn-center" : what == "shield" ? "/usr/bin/nexora-antivirus-center" : "/usr/bin/nexora-security-center", what == "usb" ? "--usb" : nullptr, nullptr);
    if (window) g_object_unref(window);
}

void closed(GDBusConnection *, const char *, const char *, const char *, const char *, GVariant *values, gpointer)
{
    if (!g_variant_is_of_type(values, G_VARIANT_TYPE("(uu)"))) return;
    guint32 id = 0;
    g_variant_get(values, "(uu)", &id, nullptr);
    state.shown.erase(id);
    state.about.erase(id);
}

void begin();

void next_line()
{
    g_data_input_stream_read_line_async(state.input, G_PRIORITY_DEFAULT, nullptr, +[](GObject *source, GAsyncResult *result, gpointer) {
        char *line = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(source), result, nullptr, nullptr);
        if (!line) {
            // The journal was restarted, or closed by an update. Not in a hurry:
            // if it fails every time, this must not keep the processor busy.
            g_clear_object(&state.input);
            g_clear_object(&state.journal);
            g_timeout_add_seconds(10, +[](gpointer) -> gboolean { begin(); return G_SOURCE_REMOVE; }, nullptr);
            return;
        }
        const auto alert = state.watcher.see(line);
        g_free(line);
        if (alert && alert->id == "firewall") {
            // Restarting the firewall stops it for an instant.
            g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, 3, +[](gpointer data) -> gboolean {
                if (!run({"systemctl", "is-active", "--quiet", "nexora-firewall.service"}).ok()) notify(*static_cast<Alert *>(data));
                return G_SOURCE_REMOVE;
            }, new Alert(*alert), +[](gpointer data) { delete static_cast<Alert *>(data); });
        } else if (alert && alert->id == "vpn") {
            // Changing from one Wi-Fi to another stops it for a few seconds. After
            // that, what matters is where the traffic goes now.
            g_timeout_add_seconds_full(G_PRIORITY_DEFAULT, 8, +[](gpointer data) -> gboolean {
                Alert now = *static_cast<Alert *>(data);
                const auto result = run({"/usr/bin/nexora-vpn", "check"});
                if (result.code == 6) now.text += " Internet passe maintenant sans protection.";
                else if (result.out.find("bloqué") != std::string::npos) now.text += " Internet reste bloqué jusqu'à son retour.";
                else return G_SOURCE_REMOVE;
                notify(now);
                return G_SOURCE_REMOVE;
            }, new Alert(*alert), +[](gpointer data) { delete static_cast<Alert *>(data); });
        } else if (alert) notify(*alert);
        next_line();
    }, nullptr);
}

void begin()
{
    auto command = journal_command();
    for (const char *option : {"--follow", "--lines=0"}) command.insert(command.begin() + 1, option);
    std::vector<const char *> arguments;
    for (const auto &word : command) arguments.push_back(word.c_str());
    arguments.push_back(nullptr);
    GSubprocessLauncher *launcher = g_subprocess_launcher_new(static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE));
    g_subprocess_launcher_setenv(launcher, "LC_ALL", "C.UTF-8", TRUE);
    // journalctl must not stay behind when the session ends.
    g_subprocess_launcher_set_child_setup(launcher, +[](gpointer) { prctl(PR_SET_PDEATHSIG, SIGTERM); }, nullptr, nullptr);
    state.journal = g_subprocess_launcher_spawnv(launcher, arguments.data(), nullptr);
    g_object_unref(launcher);
    if (!state.journal) return g_main_loop_quit(state.loop);
    state.input = g_data_input_stream_new(g_subprocess_get_stdout_pipe(state.journal));
    next_line();
}

}

// Lives in the session of the person, without any special right.
int watch_alerts()
{
    if (!journal_readable()) {
        std::cout << "Alertes en direct impossibles : ce compte n'a pas le droit de lire le journal du système.\n";
        return 0;
    }
    GError *error = nullptr;
    state.bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (!state.bus) {
        const std::string why = error->message;
        g_error_free(error);
        throw Error("Pas de session de bureau : " + why);
    }
    state.loop = g_main_loop_new(nullptr, FALSE);
    // Only one at a time, or every alert would show twice.
    g_bus_own_name_on_connection(state.bus, "org.nexora.security.Alerts", G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
        +[](GDBusConnection *, const char *, gpointer) { begin(); },
        +[](GDBusConnection *, const char *, gpointer) { g_main_loop_quit(state.loop); }, nullptr, nullptr);
    for (const auto &[signal, handler] : {std::pair {"ActionInvoked", &clicked}, std::pair {"NotificationClosed", &closed}})
        g_dbus_connection_signal_subscribe(state.bus, "org.freedesktop.Notifications", "org.freedesktop.Notifications", signal, "/org/freedesktop/Notifications", nullptr, G_DBUS_SIGNAL_FLAGS_NONE, handler, nullptr, nullptr);
    g_main_loop_run(state.loop);
    return 0;
}

}
