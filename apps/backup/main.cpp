#include "backup/store.hpp"
#include "common/process.hpp"
#include "common/text.hpp"

#include <algorithm>
#include <csignal>
#include <ctime>
#include <filesystem>
#include <gio/gio.h>
#include <iostream>
#include <iterator>
#include <sys/resource.h>
#include <unistd.h>

using namespace nexora;
using namespace nexora::backup;

namespace {

constexpr const char *usage =
    "Usage : nexora-backup COMMANDE\n"
    "\n"
    "  status                         où en est la sauvegarde\n"
    "  drives                         les disques où elle peut aller\n"
    "  setup DISQUE [--join DOSSIER]  prépare un disque ; le mot de passe se donne\n"
    "                                 sur l'entrée, une ligne vide pour aucun\n"
    "  run                            sauvegarde maintenant\n"
    "  auto on|off                    sauvegarde dès que le disque est branché\n"
    "  folder add|remove DOSSIER      les dossiers à garder\n"
    "  folder ignore|unignore DOSSIER ceux à laisser de côté\n"
    "  versions                       les versions enregistrées\n"
    "  files VERSION DOSSIER          ce qu'il y a dans une version\n"
    "  restore VERSION CHEMIN [OÙ]    remet un fichier ou un dossier, sans rien écraser\n"
    "  check                          relit la sauvegarde\n"
    "  forget                         n'utilise plus ce disque, sans rien effacer dessus\n";

bool plain = false; // for the window: values separated by tabs, and the progress

// Says something in a bubble of the desktop. "previous" is replaced by the new one.
guint32 bubble(const std::string &title, const std::string &text, guint32 previous, bool urgent)
{
    GDBusConnection *bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, nullptr);
    if (!bus) return 0;
    GVariantBuilder actions, hints;
    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&hints, "{sv}", "urgency", g_variant_new_byte(urgent ? 2 : 1));
    g_variant_builder_add(&hints, "{sv}", "desktop-entry", g_variant_new_string("org.nexora.backup"));
    char *safe = g_markup_escape_text(text.c_str(), -1);
    GVariant *answer = g_dbus_connection_call_sync(bus, "org.freedesktop.Notifications", "/org/freedesktop/Notifications", "org.freedesktop.Notifications", "Notify",
        g_variant_new("(susssasa{sv}i)", "NEXORA Sauvegarde", previous, "org.nexora.backup", title.c_str(), safe, &actions, &hints, urgent ? 0 : 10000),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, nullptr);
    g_free(safe);
    guint32 id = 0;
    if (answer) {
        g_variant_get(answer, "(u)", &id);
        g_variant_unref(answer);
    }
    g_object_unref(bus);
    return id;
}

Settings ready()
{
    Settings settings = load();
    if (settings.uuid.empty()) throw Error("Aucun disque de sauvegarde choisi. Ouvre « Sauvegarde » dans le menu.", not_ready);
    return settings;
}

int show_status()
{
    const Settings settings = load();
    const Last last = load_last();
    bool here = false;
    std::string place;
    long long free = -1;
    if (!settings.uuid.empty())
        for (const auto &drive : drives()) if (drive.uuid == settings.uuid) { here = true; place = drive.place; free = drive.free; }
    if (plain) {
        std::cout << write_settings(settings) << write_last(last) << "here=" << here << "\nplace=" << escape(place) << "\nfree=" << free << "\nhome=" << escape(home()) << '\n';
        return 0;
    }
    if (settings.uuid.empty()) {
        std::cout << "Aucune sauvegarde pour l'instant.\nBranche un disque, puis : nexora-backup drives\n";
        return not_ready;
    }
    std::cout << "Disque        " << settings.label << (here ? " (branché)" : " (pas branché)") << "\nDernière      " << when_text(last.when, std::time(nullptr));
    if (last.when) std::cout << ", " << last.files << " fichiers, " << size_text(last.bytes);
    std::cout << "\nAutomatique   " << (settings.automatic ? "oui, dès que le disque est branché" : "non") << "\nMot de passe  " << (settings.secret ? "oui" : "non") << '\n';
    for (const auto &path : settings.keep) std::cout << "Garde         " << path << '\n';
    for (const auto &path : settings.leave) std::cout << "Laisse        " << path << '\n';
    if (last.skipped) std::cout << "Attention     " << last.skipped << " fichier(s) n'ont pas pu être lus\n";
    if (!last.problem.empty()) std::cout << "Problème      " << last.problem << '\n';
    return 0;
}

int show_drives()
{
    const auto list = drives();
    for (const auto &drive : list) {
        if (plain) std::cout << drive.uuid << '\t' << escape(drive.label) << '\t' << drive.size << '\t' << drive.free << '\t' << drive.removable << '\t' << drive.kind << '\t' << escape(drive.place) << '\n';
        else std::cout << drive.uuid << "  " << drive.label << ", " << size_text(drive.size) << (drive.free >= 0 ? ", " + size_text(drive.free) + " libres" : "") << (drive.removable ? "" : " (dans le PC)") << '\n';
    }
    if (list.empty() && !plain) std::cout << "Aucun disque utilisable. Branche un disque dur externe ou une clé USB.\n";
    return 0;
}

// The device or its number, whichever the person has under the eyes.
std::string find_drive(const std::string &name)
{
    for (const auto &drive : drives()) if (drive.uuid == name || drive.device == name) return drive.uuid;
    throw Error("Ce disque n'est pas utilisable pour une sauvegarde. Regarde : nexora-backup drives", no_drive);
}

int setup(const std::vector<std::string> &words)
{
    if (words.size() != 1 && !(words.size() == 3 && words[1] == "--join")) throw Error(usage, 2);
    const std::string uuid = find_drive(words[0]);
    std::string password;
    if (isatty(STDIN_FILENO)) std::cerr << "Mot de passe (vide : aucun) : ";
    std::getline(std::cin, password);
    prepare(uuid, password, words.size() == 3 ? words[2] : "");
    if (!plain) std::cout << "Le disque est prêt. Pour commencer : nexora-backup run\n";
    return 0;
}

// The same words for the window and for a terminal.
Watch progress()
{
    return [before = -1](const Step &step) mutable {
        if (plain) std::cout << "progress\t" << step.percent << '\t' << step.files << '\t' << step.all_files << '\t' << step.bytes << '\t' << step.all_bytes << std::endl;
        else if (step.percent != before && isatty(STDOUT_FILENO)) std::cout << '\r' << step.percent << " %  " << size_text(step.bytes) << " sur " << size_text(step.all_bytes) << "    " << std::flush;
        before = step.percent;
    };
}

int run_now(bool by_itself)
{
    // The person works meanwhile: their programs go first.
    ::setpriority(PRIO_PROCESS, 0, 10);
    const Settings settings = by_itself ? load() : ready();
    if (by_itself) {
        if (settings.uuid.empty() || !settings.automatic) return 0;
        const auto list = drives();
        if (std::none_of(list.begin(), list.end(), [&](const Drive &drive) { return drive.uuid == settings.uuid; })) return 0;
        // Closing a drive and opening it again must not start over.
        if (std::time(nullptr) - load_last().when < 3600) return 0;
    }
    // systemd says when it is the clock that started us. A drive that always stays
    // plugged in would otherwise give a bubble every few hours.
    const bool speak = by_itself && !g_getenv("TRIGGER_UNIT");
    guint32 shown = 0;
    try {
        Shelf shelf(settings.uuid, !by_itself);
        if (speak) shown = bubble("Sauvegarde en cours", "Ne débranche pas « " + settings.label + " ».", 0, false);
        const Last last = run_backup(settings, shelf, progress());
        const bool closed = shelf.close();
        if (speak) bubble("Sauvegarde terminée", closed ? "Tu peux débrancher « " + settings.label + " »." : "Éjecte « " + settings.label + " » avant de le débrancher.", shown, false);
        if (plain) std::cout << "done\t" << last.files << '\t' << last.bytes << '\t' << last.added << '\t' << last.skipped << '\n';
        else if (!by_itself) std::cout << (isatty(STDOUT_FILENO) ? "\r" : "") << "Sauvegardé : " << last.files << " fichiers, " << size_text(last.bytes) << " (" << size_text(last.added) << " de nouveau).\n";
        if (last.skipped && !by_itself) std::cerr << last.skipped << " fichier(s) n'ont pas pu être lus.\n";
        return last.skipped && !by_itself ? incomplete : 0;
    } catch (const Error &error) {
        // The window already runs one, or the drive left at once: nothing to say.
        if (by_itself && (error.code() == busy || error.code() == no_drive)) return 0;
        if (by_itself) bubble("La sauvegarde n'a pas marché", error.what(), shown, true);
        throw;
    }
}

int change_folder(const std::vector<std::string> &words)
{
    if (words.size() != 2 || words[1].empty() || words[1][0] != '/') throw Error("Usage : nexora-backup folder add|remove|ignore|unignore /CHEMIN/COMPLET", 2);
    Settings settings = load();
    std::string path = std::filesystem::path(words[1]).lexically_normal().string();
    if (path.size() > 1 && path.back() == '/') path.pop_back();
    const bool keep = words[0] == "add" || words[0] == "remove", more = words[0] == "add" || words[0] == "ignore";
    if (!keep && !more && words[0] != "unignore") throw Error("Usage : nexora-backup folder add|remove|ignore|unignore /CHEMIN/COMPLET", 2);
    auto &list = keep ? settings.keep : settings.leave;
    const auto found = std::find(list.begin(), list.end(), path);
    if (more) {
        std::error_code problem;
        if (!std::filesystem::is_directory(path, problem)) throw Error("Ce dossier n'existe pas : " + path);
        if (found == list.end()) list.push_back(path);
    } else {
        if (found == list.end()) throw Error("Ce dossier n'est pas dans la liste : " + path);
        if (keep && list.size() == 1) throw Error("Il faut garder au moins un dossier.");
        list.erase(found);
    }
    save(settings);
    return 0;
}

int show_versions()
{
    const Settings settings = ready();
    const Shelf shelf(settings.uuid, true);
    const auto list = versions(settings, shelf);
    for (const auto &version : list) {
        if (plain) {
            std::cout << version.id << '\t' << version.when << '\t' << version.bytes;
            for (const auto &folder : version.folders) std::cout << '\t' << escape(folder);
            std::cout << '\n';
        } else std::cout << version.id << "  " << when_text(version.when, std::time(nullptr)) << (version.bytes ? ", " + size_text(version.bytes) : "") << '\n';
    }
    if (list.empty() && !plain) std::cout << "Aucune version pour l'instant.\n";
    return 0;
}

int show_files(const std::vector<std::string> &words)
{
    if (words.size() != 2) throw Error(usage, 2);
    const Settings settings = ready();
    const Shelf shelf(settings.uuid, true);
    for (const auto &entry : files(settings, shelf, words[0], words[1])) {
        if (plain) std::cout << (entry.folder ? "d" : "f") << '\t' << entry.size << '\t' << entry.when << '\t' << escape(entry.name) << '\n';
        else std::cout << entry.name << (entry.folder ? "/" : "  " + size_text(entry.size)) << '\n';
    }
    return 0;
}

int put_back(const std::vector<std::string> &words)
{
    if (words.size() != 2 && words.size() != 3) throw Error(usage, 2);
    const Settings settings = ready();
    const Shelf shelf(settings.uuid, true);
    const std::string where = restore(settings, shelf, words[0], words[1], words.size() == 3 ? words[2] : "", progress());
    std::cout << (plain ? "done\t" + escape(where) : "Remis dans " + where) << '\n';
    return 0;
}

int check()
{
    const Settings settings = ready();
    const Shelf shelf(settings.uuid, true);
    verify(settings, shelf);
    if (!plain) std::cout << "La sauvegarde est en bon état.\n";
    return 0;
}

// Once at each login, then it is gone: nothing stays in memory to watch a date.
int remind()
{
    const Settings settings = load();
    const Last last = load_last();
    const long long days = (std::time(nullptr) - last.when) / 86400;
    if (settings.uuid.empty() || days < 14) return 0;
    bubble("Pense à ta sauvegarde", (last.when ? "La dernière date d'" + std::string(days < 60 ? "il y a " + std::to_string(days) + " jours" : "il y a plus de deux mois") : "Elle n'a encore jamais été faite")
        + ". Branche « " + settings.label + " ».", 0, false);
    return 0;
}

int forget()
{
    Settings settings = load();
    automatic(settings, false);
    std::error_code problem;
    for (const auto &path : {settings_file(), password_file(), last_file()}) std::filesystem::remove(path, problem);
    return 0;
}

}

int main(int argc, char **argv)
{
    std::vector<std::string> words(argv + 1, argv + argc);
    if (const auto at = std::find(words.begin(), words.end(), "--plain"); at != words.end()) {
        plain = true;
        words.erase(at);
    }
    const std::string command = words.empty() ? "" : words.front();
    if (!words.empty()) words.erase(words.begin());
    std::signal(SIGINT, [](int) { stop(); });
    std::signal(SIGTERM, [](int) { stop(); });
    std::signal(SIGPIPE, SIG_IGN);
    try {
        if (getuid() == 0) throw Error("À lancer avec ton compte, pas en administrateur.", 2);
        if (command == "status" && words.empty()) return show_status();
        if (command == "drives" && words.empty()) return show_drives();
        if (command == "setup") return setup(words);
        if (command == "run" && words.empty()) return run_now(false);
        if (command == "run" && words == std::vector<std::string> {"--auto"}) return run_now(true);
        if (command == "auto" && words.size() == 1 && (words[0] == "on" || words[0] == "off")) {
            Settings settings = ready();
            automatic(settings, words[0] == "on");
            return 0;
        }
        if (command == "folder") return change_folder(words);
        if (command == "versions" && words.empty()) return show_versions();
        if (command == "files") return show_files(words);
        if (command == "restore") return put_back(words);
        if (command == "check" && words.empty()) return check();
        if (command == "remind" && words.empty()) return remind();
        if (command == "existing" && words.size() == 1) {
            const Shelf shelf(find_drive(words[0]), true);
            for (const auto &folder : existing(shelf.place())) std::cout << escape(folder) << '\n';
            return 0;
        }
        if (command == "forget" && words.empty()) return forget();
        std::cerr << usage;
        return command == "help" || command == "--help" ? 0 : 2;
    } catch (const Error &error) {
        std::cerr << error.what() << '\n';
        return error.code();
    } catch (const std::exception &error) {
        std::cerr << "Problème : " << error.what() << '\n';
        return 1;
    }
}
