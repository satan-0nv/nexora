#include "shield/engine.hpp"

#include "common/process.hpp"
#include "common/text.hpp"

#include <csignal>
#include <filesystem>
#include <glib.h>
#include <iostream>
#include <unistd.h>

using namespace nexora;
using namespace nexora::shield;

namespace {

const char *const help =
    "Bouclier NEXORA : surveille ce que font les programmes, depuis le noyau.\n"
    "Un programme dangereux est mis en pause. Toi seul décides de la suite.\n"
    "\n"
    "  nexora-shield status           s'il est allumé, et ce qui attend ta décision\n"
    "  nexora-shield list             ce qu'il a vu\n"
    "  nexora-shield stop NUMÉRO      arrête pour de bon un programme en pause\n"
    "  nexora-shield allow NUMÉRO     le laisse repartir, maintenant et plus tard\n"
    "  nexora-shield forbid FICHIER   le noyau refusera de lancer ce fichier\n"
    "  nexora-shield permit FICHIER   ce fichier peut de nouveau être lancé\n"
    "  nexora-shield on|off           allume ou éteint le bouclier\n";

void need_root(char **argv)
{
    if (geteuid() == 0) return;
    std::vector<char *> command = {const_cast<char *>("sudo"), const_cast<char *>("--"), const_cast<char *>("/usr/bin/nexora-shield")};
    for (char **argument = argv + 1; *argument; argument++) command.push_back(*argument);
    command.push_back(nullptr);
    execvp("sudo", command.data());
    throw Error("Cette action demande les droits d'administrateur.");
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

const char *state(const std::string &word)
{
    return word == "paused" ? "EN PAUSE" : word == "stopped" ? "arrêté" : word == "allowed" ? "autorisé" : word == "over" ? "terminé" : "signalé";
}

int show_status(bool machine)
{
    if (!running()) {
        std::cout << (machine ? "on=0\n" : "Bouclier : éteint (sudo nexora-shield on)\n");
        return machine ? 0 : off;
    }
    const std::string text = ask("status");
    if (machine) return std::cout << "on=1\n" << text, 0;
    const auto values = pairs(text);
    const auto value = [&](const char *name) { const auto found = values.find(name); return found == values.end() ? std::string("0") : found->second; };
    std::cout << "Bouclier : allumé\nProgrammes en pause : " << value("paused") << "\nFichiers bloqués : " << value("forbidden") << '\n';
    // Saying nothing would let believe that everything was seen.
    if (value("lost") != "0") std::cout << "Attention : " << value("lost") << " événements sont arrivés trop vite et n'ont pas été vus.\n";
    return 0;
}

int show_list(bool machine)
{
    const std::string text = ask("list");
    if (machine) return std::cout << text, 0;
    bool waiting = false;
    for (const auto &line : lines(text)) {
        const auto parts = split(line, '\t');
        if (parts.size() != 7) continue;
        waiting = waiting || parts[2] == "paused";
        std::cout << parts[0] << "  " << when(std::strtoll(parts[1].c_str(), nullptr, 10)) << "  " << state(parts[2]) << "  " << parts[6] << '\n';
    }
    if (text.empty()) std::cout << "Rien à signaler.\n";
    if (waiting) std::cout << "\nPour chaque programme en pause : nexora-shield stop NUMÉRO, ou nexora-shield allow NUMÉRO si tu le connais.\n";
    return 0;
}

int change(bool yes)
{
    if (!yes && running() && pairs(ask("status"))["paused"] != "0")
        throw Error("Des programmes sont en pause : décide d'abord pour chacun (nexora-shield list). Sinon, ils resteraient figés.");
    const auto result = run({"systemctl", yes ? "enable" : "disable", "--now", "nexora-shield.service"});
    if (!result.ok()) {
        if (yes) run({"systemctl", "disable", "nexora-shield.service"});
        throw Error(yes ? "Le bouclier n'a pas pu démarrer. La raison est dans : journalctl -u nexora-shield" : "Le bouclier n'a pas pu être éteint.");
    }
    std::cout << (yes ? "Bouclier allumé, aussi au prochain démarrage.\n" : "Bouclier éteint.\n");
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
    const bool machine = arguments.size() == 2 && arguments[1] == "--machine";
    if (command == "daemon" && arguments.size() == 1) return serve();
    if (command == "status" && (arguments.size() == 1 || machine)) return show_status(machine);
    if (command == "list" && (arguments.size() == 1 || machine)) return show_list(machine);
    if ((command == "on" || command == "off") && arguments.size() == 1) return need_root(argv), change(command == "on");
    if (arguments.size() == 2) {
        const std::string &value = arguments[1];
        if (command == "stop") return ask("stop " + value), std::cout << "Programme arrêté. Ses fichiers sont toujours là.\n", 0;
        if (command == "allow") return need_root(argv), ask("allow " + value), std::cout << "Le programme repart.\n", 0;
        if (command == "forbid" || command == "permit") {
            ask(command + " " + to_uri(std::filesystem::absolute(from_uri(value)).lexically_normal().string()));
            std::cout << (command == "forbid" ? "Le noyau refusera de lancer ce fichier.\n" : "Ce fichier peut de nouveau être lancé.\n");
            return 0;
        }
    }
    throw Error(help, 2);
}

}

int main(int argc, char **argv)
{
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
