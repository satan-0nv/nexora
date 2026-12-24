#include "antivirus/engine.hpp"
#include "common/process.hpp"
#include "common/text.hpp"

#include <chrono>
#include <csignal>
#include <filesystem>
#include <iostream>
#include <gio/gio.h>
#include <unistd.h>

using namespace nexora;
using namespace nexora::antivirus;
namespace fs = std::filesystem;

namespace {

const char *const help =
    "NEXORA Antivirus : cherche les virus connus avec ClamAV. Ne supprime jamais rien tout seul.\n"
    "\n"
    "  nexora-antivirus status                signatures, surveillance et quarantaine\n"
    "  nexora-antivirus scan quick            là où un virus arrive et se cache\n"
    "  nexora-antivirus scan full             tous les fichiers que tu peux lire (long)\n"
    "  nexora-antivirus scan FICHIER...       fichiers, dossiers ou clés USB\n"
    "  nexora-antivirus starts                programmes suspects lancés tout seuls\n"
    "  nexora-antivirus quarantine            fichiers mis de côté\n"
    "  nexora-antivirus keep FICHIER...       met un fichier en quarantaine\n"
    "  nexora-antivirus restore|erase NUMÉRO  le remet à sa place, ou le supprime\n"
    "  nexora-antivirus ignore FICHIER...     ne plus signaler ce fichier\n"
    "  nexora-antivirus history               dernières analyses\n"
    "  nexora-antivirus guard on|off          analyse chaque nouveau téléchargement\n"
    "  nexora-antivirus install               installe ClamAV et ses signatures\n"
    "  nexora-antivirus update                met à jour les signatures\n"
    "  nexora-antivirus daily on|off          les met à jour chaque jour\n";

void need_root(char **argv)
{
    if (geteuid() == 0) return;
    std::vector<char *> command = {const_cast<char *>("sudo"), const_cast<char *>("--"), const_cast<char *>("/usr/bin/nexora-antivirus")};
    for (char **argument = argv + 1; *argument; argument++) command.push_back(*argument);
    command.push_back(nullptr);
    execvp("sudo", command.data());
    throw Error("Cette action demande les droits d'administrateur.");
}

bool take(std::vector<std::string> &arguments, const std::string &name)
{
    // What follows "--" is a file, even if its name starts with a dash.
    for (auto item = arguments.begin(); item != arguments.end() && *item != "--"; ++item) {
        if (*item != name) continue;
        arguments.erase(item);
        return true;
    }
    return false;
}

// The shield may be off, and the file may belong to the system: nothing else
// depends on this.
void tell_shield(const char *order, const std::string &path)
{
    if (access("/run/nexora-shield/socket", F_OK) == 0) run({"/usr/bin/nexora-shield", order, path});
}

std::string when(long long time)
{
    GDateTime *date = g_date_time_new_from_unix_local(time);
    char *text = date ? g_date_time_format(date, "%d/%m/%Y %H:%M") : nullptr;
    const std::string result = text ? text : "?";
    g_free(text);
    if (date) g_date_time_unref(date);
    return result;
}

// For the screen: a file name may hide orders for the terminal. A script gets the
// real name, whatever its encoding.
std::string shown(const std::string &path)
{
    if (!isatty(STDOUT_FILENO)) return path;
    char *valid = g_filename_display_name(path.c_str());
    std::string result = valid;
    g_free(valid);
    for (char &c : result)
        if (g_ascii_iscntrl(c)) c = '?';
    return result;
}

int show_status(bool machine)
{
    const Signatures known = signatures();
    const auto visits = history();
    const auto waiting = kept().size();
    if (machine) {
        std::cout << "program=" << known.program << "\nsignatures=" << known.present << "\ndays=" << known.days << "\ndaily=" << known.daily
                  << "\nguard=" << guarding() << "\nfolder=" << to_uri(downloads()) << "\nkept=" << waiting << "\nlast=" << (visits.empty() ? 0 : visits.front().when) << '\n';
        return 0;
    }
    if (!known.program) std::cout << "Antivirus : pas installé (sudo nexora-antivirus install)\n";
    else if (!known.present) std::cout << "Antivirus : ses signatures manquent (sudo nexora-antivirus update)\n";
    else std::cout << "Signatures : " << (known.days == 0 ? "à jour" : "de " + std::to_string(known.days) + (known.days == 1 ? " jour" : " jours")) << (known.daily ? ", mises à jour chaque jour" : "") << '\n';
    std::cout << "Surveillance des téléchargements : " << (guarding() ? "allumée" : "éteinte") << "\nQuarantaine : " << waiting << (waiting > 1 ? " fichiers" : " fichier")
              << "\nDernière analyse : " << (visits.empty() ? "jamais" : when(visits.front().when)) << '\n';
    return 0;
}

int look(std::vector<std::string> arguments)
{
    const bool machine = take(arguments, "--machine"), from_guard = take(arguments, "--guard");
    if (!arguments.empty() && arguments[0] == "--") arguments.erase(arguments.begin());
    else if (!arguments.empty() && arguments[0].size() > 1 && arguments[0][0] == '-') throw Error(help, 2);
    if (arguments.empty()) throw Error(help, 2);
    std::string kind = from_guard ? "download" : "chosen";
    std::vector<std::string> targets;
    if (arguments.size() == 1 && (arguments[0] == "quick" || arguments[0] == "full")) {
        kind = arguments[0];
        targets = kind == "quick" ? quick_places() : everything();
    } else {
        for (const auto &argument : arguments) {
            std::error_code problem;
            const fs::path path = fs::absolute(from_uri(argument), problem);
            if (problem || !fs::exists(path, problem)) throw Error("Introuvable : " + argument);
            targets.push_back(path.string());
        }
    }

    const bool terminal = !machine && isatty(STDERR_FILENO);
    auto last = std::chrono::steady_clock::time_point {};
    Report report = scan(targets, [&](unsigned long done, unsigned long total) {
        // Thousands of small files each second: nobody can read that fast.
        const auto now = std::chrono::steady_clock::now();
        if (done != total && now - last < std::chrono::milliseconds(250)) return;
        last = now;
        if (machine) std::cout << "progress\t" << done << '\t' << total << std::endl;
        else if (terminal) std::cerr << "\r" << (done == 0 ? "Chargement des signatures..." : std::to_string(done) + " / " + std::to_string(total) + " fichiers     ") << std::flush;
    });
    if (terminal) std::cerr << "\r\033[K";
    if (kind == "quick" || kind == "full") report.strange = strange_starts();
    // The result matters more than the history: another account may have no folder.
    try { remember(kind, report); } catch (const Error &) { }
    // From now on the kernel refuses to start them, if the shield is on.
    for (const auto &item : report.found) tell_shield("forbid", item.path);

    if (machine) {
        for (const auto &item : report.found) std::cout << "found\t" << to_uri(item.path) << '\t' << item.name << '\n';
        for (const auto &item : report.strange) std::cout << "strange\t" << to_uri(item.path) << '\t' << item.name << '\n';
        std::cout << "end\t" << report.files << '\t' << report.skipped << '\n';
        return report.found.empty() ? 0 : suspicious;
    }
    if (!report.found.empty()) {
        std::cout << "Fichiers suspects (" << report.found.size() << ") :\n";
        for (const auto &item : report.found) std::cout << "  " << shown(item.path) << ": " << item.name << '\n';
        std::cout << "Rien n'a été supprimé. N'ouvre pas ces fichiers. Pour en mettre un de côté : nexora-antivirus keep FICHIER\n"
                     "Un antivirus peut aussi se tromper : si le fichier vient d'une source sûre, vérifie avant de l'effacer.\n";
    } else std::cout << "Aucun virus connu trouvé dans " << report.files << (report.files > 1 ? " fichiers" : " fichier") << ". Un virus récent ou caché peut échapper à l'analyse.\n";
    if (!report.strange.empty()) {
        std::cout << "\nÀ vérifier, lancé tout seul :\n";
        for (const auto &item : report.strange) std::cout << "  " << shown(item.path) << " : " << item.name << '\n';
    }
    if (report.skipped) std::cout << "\nAttention : " << report.skipped << (report.skipped > 1 ? " fichiers ou dossiers n'ont pas pu être lus, donc pas analysés.\n" : " fichier ou dossier n'a pas pu être lu, donc pas analysé.\n");
    if (const long days = signatures().days; days > 7) std::cout << "\nAttention : les signatures ont " << days << " jours. Mets-les à jour : sudo nexora-antivirus update\n";
    return report.found.empty() ? 0 : suspicious;
}

int update()
{
    if (access("/usr/bin/freshclam", X_OK) != 0) throw Error("L'antivirus n'est pas installé : sudo nexora-antivirus install", missing);
    if (!run({"freshclam", "--quiet"}).ok()) throw Error("Les signatures n'ont pas pu être téléchargées. Es-tu connecté à Internet ? Le site limite aussi le nombre d'essais par jour.");
    std::cout << "L'antivirus est prêt et ses signatures sont à jour.\n";
    return 0;
}

void daily(bool on)
{
    if (!run({"systemctl", on ? "enable" : "disable", "--now", "clamav-freshclam-once.timer"}).ok()) throw Error("La mise à jour de chaque jour n'a pas pu être changée.");
}

int install()
{
    if (access("/usr/bin/clamscan", X_OK) != 0 && !run({"pacman", "-S", "--needed", "--noconfirm", "clamav"}).ok())
        throw Error("ClamAV n'a pas pu être installé. Mets d'abord le système à jour (nexora-update), puis réessaie.");
    const int code = update();
    // Old signatures are worse than none: they look like a protection.
    try { daily(true); } catch (const Error &error) { std::cerr << error.what() << '\n'; }
    return code;
}

int show_kept(bool machine)
{
    const auto files = kept();
    for (const auto &item : files) {
        if (machine) std::cout << item.id << '\t' << to_uri(item.path) << '\t' << item.name << '\t' << item.when << '\n';
        else std::cout << item.id << "  " << when(item.when) << "  " << shown(item.path) << ": " << item.name << '\n';
    }
    if (files.empty() && !machine) std::cout << "La quarantaine est vide.\n";
    return 0;
}

int show_history(bool machine)
{
    const auto visits = history();
    for (const auto &item : visits) {
        if (machine) { std::cout << item.when << '\t' << item.kind << '\t' << item.files << '\t' << item.found << '\t' << item.skipped << '\n'; continue; }
        const char *kind = item.kind == "quick" ? "rapide" : item.kind == "full" ? "complète" : item.kind == "download" ? "téléchargement" : "choisie";
        std::cout << when(item.when) << "  " << kind << " : " << item.files << " fichiers, " << item.found << " suspects\n";
    }
    if (visits.empty() && !machine) std::cout << "Aucune analyse pour l'instant.\n";
    return 0;
}

int change_guard(bool on)
{
    set_guard(on);
    if (on) {
        // Starts now; at the next login the session does it.
        const char *const command[] = {"/usr/bin/nexora-antivirus", "guard", "watch", nullptr};
        g_spawn_async("/", const_cast<char **>(command), nullptr, static_cast<GSpawnFlags>(G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL),
            +[](gpointer) { setsid(); }, nullptr, nullptr, nullptr);
    }
    std::cout << (on ? "Chaque nouveau fichier de " + shown(downloads()) + " sera analysé.\n" : "Les téléchargements ne sont plus analysés.\n");
    return 0;
}

int main_command(int argc, char **argv)
{
    std::vector<std::string> arguments(argv + 1, argv + argc);
    if (arguments.empty() || arguments[0] == "--help" || arguments[0] == "-h" || arguments[0] == "help") {
        std::cout << help;
        return 0;
    }
    const std::string command = arguments[0];
    arguments.erase(arguments.begin());
    if (command == "scan") return look(arguments);
    const bool machine = take(arguments, "--machine");
    const std::string first = arguments.empty() ? "" : arguments[0];
    const bool one = arguments.size() == 1, toggle = one && (first == "on" || first == "off");

    if (command == "status" && arguments.empty()) return show_status(machine);
    if (command == "quarantine" && arguments.empty()) return show_kept(machine);
    if (command == "history" && arguments.empty()) return show_history(machine);
    if (command == "starts" && arguments.empty()) {
        const auto found = strange_starts();
        for (const auto &item : found) std::cout << shown(item.path) << " : " << item.name << '\n';
        if (found.empty()) std::cout << "Rien de suspect parmi les programmes lancés tout seuls.\n";
        return found.empty() ? 0 : suspicious;
    }
    if (command == "keep" && !arguments.empty()) {
        std::string name = "choisi à la main";
        // The window also says which virus it was.
        if (arguments.size() == 3 && arguments[0] == "--name") name = arguments[1], arguments.erase(arguments.begin(), arguments.begin() + 2);
        for (const auto &argument : arguments) {
            const Kept item = keep(fs::absolute(from_uri(argument)).string(), name);
            std::cout << "Mis en quarantaine : " << shown(item.path) << '\n';
            // The window has a button for it.
            if (isatty(STDOUT_FILENO)) std::cout << "Pour le remettre : nexora-antivirus restore " << item.id << '\n';
        }
        return 0;
    }
    if (command == "restore" && one) {
        const Kept item = restore(first);
        tell_shield("permit", item.path);
        std::cout << "Remis à sa place : " << shown(item.path) << '\n';
        return 0;
    }
    if (command == "erase" && one) return std::cout << "Supprimé : " << shown(erase(first).path) << '\n', 0;
    if (command == "ignore" && !arguments.empty()) {
        for (const auto &argument : arguments) {
            const std::string path = fs::absolute(from_uri(argument)).string();
            ignore(path);
            tell_shield("permit", path);
        }
        std::cout << "Ce contenu ne sera plus signalé.\n";
        return 0;
    }
    if (command == "guard" && toggle) return change_guard(first == "on");
    if (command == "guard" && one && first == "watch") return guard();
    if (command == "install" && arguments.empty()) return need_root(argv), install();
    if (command == "update" && arguments.empty()) return need_root(argv), update();
    if (command == "daily" && toggle) {
        need_root(argv);
        daily(first == "on");
        std::cout << (first == "on" ? "Les signatures seront mises à jour chaque jour.\n" : "Les signatures ne seront plus mises à jour toutes seules.\n");
        return 0;
    }
    throw Error(help, 2);
}

}

int main(int argc, char **argv)
{
    // "nexora-antivirus history | head" is not an error.
    std::signal(SIGPIPE, SIG_IGN);
    try {
        return main_command(argc, argv);
    } catch (const Error &error) {
        std::cerr << error.what() << '\n';
        return error.code();
    } catch (const std::exception &error) {
        std::cerr << "Erreur inattendue : " << error.what() << '\n';
        return 1;
    }
}
