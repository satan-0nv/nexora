#include "antivirus/engine.hpp"

#include "common/text.hpp"

#include <csignal>
#include <filesystem>
#include <fstream>
#include <gio/gio.h>
#include <iostream>
#include <map>
#include <sys/prctl.h>
#include <sys/stat.h>

// Reads the files that arrive in the download folder, once each. Between two
// downloads this only waits: the signatures are not kept in memory, which would
// cost more than 1 GB all day long.
namespace nexora::antivirus {

namespace fs = std::filesystem;

namespace {

struct Guard {
    GMainLoop *loop = nullptr;
    GDBusConnection *bus = nullptr;
    GFileMonitor *folder = nullptr, *setting = nullptr;
    std::set<std::string> waiting;
    std::map<std::string, long long> seen;
    std::map<guint32, Find> shown;
    guint timer = 0;
    bool reading = false, told = false;
};

Guard state;

fs::path setting() { return fs::path(g_get_user_config_dir()) / "nexora" / "antivirus-guard"; }

void notify(const std::string &title, const std::string &text, const Find *found)
{
    char *body = g_markup_escape_text(text.c_str(), -1);
    GVariantBuilder actions, hints;
    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    for (const char *word : {"default", "Ouvrir"}) g_variant_builder_add(&actions, "s", word);
    if (found) for (const char *word : {"keep", "Mettre en quarantaine"}) g_variant_builder_add(&actions, "s", word);
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    // A virus stays on the screen until somebody answers.
    g_variant_builder_add(&hints, "{sv}", "urgency", g_variant_new_byte(found ? 2 : 1));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("org.nexora.antivirus"));
    g_dbus_connection_call(state.bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
        g_variant_new("(susssasa{sv}i)", "NEXORA Antivirus", 0u, "org.nexora.antivirus", title.c_str(), body, &actions, &hints, -1),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, -1, nullptr,
        +[](GObject *source, GAsyncResult *result, gpointer data) {
            Find *about = static_cast<Find *>(data);
            if (GVariant *answer = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, nullptr)) {
                guint32 id = 0;
                g_variant_get(answer, "(u)", &id);
                g_variant_unref(answer);
                state.shown[id] = about ? *about : Find {};
            }
            delete about;
        }, found ? new Find(*found) : nullptr);
    g_free(body);
}

void clicked(GDBusConnection *, const char *, const char *, const char *, const char *, GVariant *values, gpointer)
{
    if (!g_variant_is_of_type(values, G_VARIANT_TYPE("(us)"))) return;
    guint32 id = 0;
    const char *action = nullptr;
    g_variant_get(values, "(u&s)", &id, &action);
    const auto about = state.shown.find(id);
    if (about == state.shown.end()) return;
    if (std::string(action) == "keep") {
        try {
            keep(about->second.path, about->second.name);
            notify("Fichier mis en quarantaine", fs::path(about->second.path).filename().string() + " ne peut plus être ouvert. Tu peux le remettre ou le supprimer dans NEXORA Antivirus.", nullptr);
        } catch (const Error &error) {
            notify("Fichier non déplacé", error.what(), nullptr);
        }
        return;
    }
    if (GSubprocess *window = g_subprocess_new(G_SUBPROCESS_FLAGS_NONE, nullptr, "/usr/bin/nexora-antivirus-center", nullptr)) g_object_unref(window);
}

void closed(GDBusConnection *, const char *, const char *, const char *, const char *, GVariant *values, gpointer)
{
    if (!g_variant_is_of_type(values, G_VARIANT_TYPE("(uu)"))) return;
    guint32 id = 0;
    g_variant_get(values, "(uu)", &id, nullptr);
    state.shown.erase(id);
}

void later();

void finished(GObject *source, GAsyncResult *result, gpointer)
{
    char *out = nullptr;
    GSubprocess *process = G_SUBPROCESS(source);
    const bool good = g_subprocess_communicate_utf8_finish(process, result, &out, nullptr, nullptr);
    const int code = good && g_subprocess_get_if_exited(process) ? g_subprocess_get_exit_status(process) : 1;
    for (const auto &line : lines(out ? out : "")) {
        const auto parts = split(line, '\t');
        if (parts.size() != 3 || parts[0] != "found") continue;
        const Find found {from_uri(parts[1]), parts[2]};
        notify("Fichier dangereux téléchargé", fs::path(found.path).filename().string() + " contient « " + found.name + " ». Ne l'ouvre pas.", &found);
    }
    // Said once: the next downloads would only repeat the same thing.
    if (code != 0 && code != suspicious && !state.told) {
        state.told = true;
        notify("Téléchargement non analysé", code == no_memory ? "Il n'y a pas assez de mémoire libre pour l'analyse." : code == missing ? "L'antivirus ou ses signatures manquent." : "L'analyse n'a pas pu aller au bout.", nullptr);
    }
    g_free(out);
    g_object_unref(process);
    state.reading = false;
    if (!state.waiting.empty()) later();
}

gboolean read_now(gpointer)
{
    state.timer = 0;
    if (state.reading) return G_SOURCE_REMOVE;
    std::vector<std::string> command = {"/usr/bin/nexora-antivirus", "scan", "--machine", "--guard", "--"};
    const std::size_t empty = command.size();
    for (const auto &path : state.waiting) {
        struct stat about {};
        if (stat(path.c_str(), &about) != 0 || !worth_reading(path)) continue;
        // The browser touches a file several times. Its size and its date say
        // whether there is something new to read.
        const long long mark = static_cast<long long>(about.st_mtim.tv_sec) * 1000003 + about.st_size;
        const auto before = state.seen.find(path);
        if (before != state.seen.end() && before->second == mark) continue;
        state.seen[path] = mark;
        command.push_back(path);
    }
    state.waiting.clear();
    if (command.size() == empty) return G_SOURCE_REMOVE;
    std::vector<const char *> arguments;
    for (const auto &word : command) arguments.push_back(word.c_str());
    arguments.push_back(nullptr);
    GSubprocessLauncher *launcher = g_subprocess_launcher_new(static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE));
    g_subprocess_launcher_set_child_setup(launcher, +[](gpointer) { prctl(PR_SET_PDEATHSIG, SIGTERM); }, nullptr, nullptr);
    GSubprocess *process = g_subprocess_launcher_spawnv(launcher, arguments.data(), nullptr);
    g_object_unref(launcher);
    if (!process) return G_SOURCE_REMOVE;
    state.reading = true;
    g_subprocess_communicate_utf8_async(process, nullptr, nullptr, finished, nullptr);
    return G_SOURCE_REMOVE;
}

// A few quiet seconds first, so that ten files are read together.
void later()
{
    if (state.timer) g_source_remove(state.timer);
    state.timer = g_timeout_add_seconds(4, read_now, nullptr);
}

void changed(GFileMonitor *, GFile *file, GFile *other, GFileMonitorEvent event, gpointer)
{
    if (event == G_FILE_MONITOR_EVENT_DELETED || event == G_FILE_MONITOR_EVENT_MOVED_OUT) return;
    char *path = g_file_get_path(event == G_FILE_MONITOR_EVENT_RENAMED && other ? other : file);
    if (path) state.waiting.insert(path);
    g_free(path);
    later();
}

void begin()
{
    GFile *folder = g_file_new_for_path(downloads().c_str());
    state.folder = g_file_monitor_directory(folder, G_FILE_MONITOR_WATCH_MOVES, nullptr, nullptr);
    g_object_unref(folder);
    if (!state.folder) {
        std::cerr << "Le dossier des téléchargements ne peut pas être surveillé.\n";
        return g_main_loop_quit(state.loop);
    }
    g_signal_connect(state.folder, "changed", G_CALLBACK(changed), nullptr);
}

}

bool guarding() { return fs::exists(setting()); }

void set_guard(bool on)
{
    std::error_code problem;
    if (!on) {
        fs::remove(setting(), problem);
        if (problem) throw Error("Le réglage n'a pas pu être changé.");
        return;
    }
    fs::create_directories(setting().parent_path(), problem);
    if (!(std::ofstream(setting()) << "on\n")) throw Error("Le réglage n'a pas pu être écrit.");
}

bool worth_reading(const std::string &path)
{
    struct stat about {};
    if (lstat(path.c_str(), &about) != 0 || !S_ISREG(about.st_mode) || about.st_size == 0) return false;
    const std::string kind = lower(fs::path(path).extension().string());
    for (const char *half : {".part", ".crdownload", ".download", ".partial", ".aria2", ".!qb"})
        if (kind == half) return false;
    // By its first bytes: the name of a file may lie.
    char bytes[12] = {};
    std::ifstream(path, std::ios::binary).read(bytes, sizeof(bytes));
    const std::string head(bytes, sizeof(bytes));
    const auto at = [&](std::size_t place, const std::string &text) { return head.compare(place, text.size(), text) == 0; };
    const bool media = at(0, "\xff\xd8\xff") || at(0, "\x89PNG\r\n") || at(0, "GIF8") || (at(0, "RIFF") && (at(8, "WEBP") || at(8, "WAVE") || at(8, "AVI ")))
        || at(0, "ID3") || at(0, "OggS") || at(0, "fLaC") || at(4, "ftyp") || at(0, "\x1a\x45\xdf\xa3");
    return !media;
}

// Lives in the session, without any special right. Ends as soon as the person
// turns it off.
int guard()
{
    if (!guarding()) return 0;
    GError *error = nullptr;
    state.bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (!state.bus) {
        const std::string why = error->message;
        g_error_free(error);
        throw Error("Pas de session de bureau : " + why);
    }
    state.loop = g_main_loop_new(nullptr, FALSE);
    GFile *file = g_file_new_for_path(setting().c_str());
    state.setting = g_file_monitor_file(file, G_FILE_MONITOR_NONE, nullptr, nullptr);
    g_object_unref(file);
    if (state.setting) g_signal_connect(state.setting, "changed", G_CALLBACK(+[](GFileMonitor *, GFile *, GFile *, GFileMonitorEvent, gpointer) {
        if (!guarding()) g_main_loop_quit(state.loop);
    }), nullptr);
    // Only one at a time, or every file would be read twice.
    g_bus_own_name_on_connection(state.bus, "org.nexora.antivirus.Guard", G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE,
        +[](GDBusConnection *, const char *, gpointer) { begin(); },
        +[](GDBusConnection *, const char *, gpointer) { g_main_loop_quit(state.loop); }, nullptr, nullptr);
    for (const auto &[signal, handler] : {std::pair {"ActionInvoked", &clicked}, std::pair {"NotificationClosed", &closed}})
        g_dbus_connection_signal_subscribe(state.bus, "org.freedesktop.Notifications", "org.freedesktop.Notifications", signal, "/org/freedesktop/Notifications", nullptr, G_DBUS_SIGNAL_FLAGS_NONE, handler, nullptr, nullptr);
    g_main_loop_run(state.loop);
    return 0;
}

}
