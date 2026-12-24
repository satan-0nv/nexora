#include "common/process.hpp"
#include "common/text.hpp"
#include "vpn/killswitch.hpp"
#include "vpn/manager.hpp"

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <iostream>
#include <termios.h>
#include <unistd.h>

using namespace nexora;
using namespace nexora::vpn;

namespace {

const char *const help =
    "NEXORA VPN\n\n"
    "  nexora-vpn list                          les VPN enregistrés\n"
    "  nexora-vpn import FICHIER... [--name NOM] [--user UTILISATEUR]\n"
    "                                           ajoute des fichiers WireGuard (.conf) ou OpenVPN (.ovpn)\n"
    "  nexora-vpn up [NOM] | down               connecte ou déconnecte\n"
    "  nexora-vpn up --fastest                  connecte le serveur le plus proche\n"
    "  nexora-vpn speed                         mesure le délai de chaque serveur\n"
    "  nexora-vpn status                        état réel de la connexion\n"
    "  nexora-vpn check                         cherche les fuites IPv4, IPv6 et DNS\n"
    "  nexora-vpn auto NOM on | off             connexion automatique\n"
    "  nexora-vpn trust [on | off]              réseau de confiance : le VPN automatique y reste coupé\n"
    "  nexora-vpn trust remove RÉSEAU           oublie un réseau de confiance\n"
    "  nexora-vpn rename NOM NOUVEAU            change le nom d'un VPN\n"
    "  nexora-vpn remove NOM                    supprime un VPN et ses clés\n"
    "  nexora-vpn protect on [--lan] | off      bloque Internet si le VPN tombe\n"
    "  nexora-vpn ip                            adresse IP publique (demandée à icanhazip.com)\n";

bool take(std::vector<std::string> &arguments, const std::string &name)
{
    for (auto item = arguments.begin(); item != arguments.end(); ++item) {
        if (*item != name) continue;
        arguments.erase(item);
        return true;
    }
    return false;
}

std::string option(std::vector<std::string> &arguments, const std::string &name)
{
    for (std::size_t i = 0; i < arguments.size(); i++) {
        if (arguments[i] != name) continue;
        if (i + 1 == arguments.size()) throw Error("Il manque une valeur après " + name + ".", 2);
        const std::string value = arguments[i + 1];
        arguments.erase(arguments.begin() + static_cast<long>(i), arguments.begin() + static_cast<long>(i) + 2);
        return value;
    }
    return {};
}

std::string ask(const char *question, bool hidden)
{
    std::string answer;
    const bool terminal = isatty(STDIN_FILENO);
    termios before {};
    if (terminal) {
        std::cerr << question << std::flush;
        if (hidden && tcgetattr(STDIN_FILENO, &before) == 0) {
            termios silent = before;
            silent.c_lflag &= ~static_cast<tcflag_t>(ECHO);
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &silent);
        }
    }
    std::getline(std::cin, answer);
    if (terminal && hidden) {
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &before);
        std::cerr << '\n';
    }
    return answer;
}

std::string size(unsigned long long bytes)
{
    const char *const units[] = {"o", "Ko", "Mo", "Go", "To"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1000 && unit < 4) value /= 1000, unit++;
    char text[32];
    std::snprintf(text, sizeof(text), unit ? "%.1f %s" : "%.0f %s", value, units[unit]);
    return text;
}

const char *label(const Entry &entry) { return entry.wireguard() ? "WireGuard" : "OpenVPN"; }

void show_list(bool machine)
{
    const State now = state();
    const auto known = entries();
    for (const auto &entry : known) {
        const bool active = now.active && now.entry.uuid == entry.uuid;
        if (machine)
            std::cout << entry.uuid << '\t' << entry.name << '\t' << label(entry) << '\t' << entry.servers.front().text() << '\t' << entry.automatic << '\t' << active << '\n';
        else
            std::cout << (active ? "● " : "○ ") << entry.name << "  (" << label(entry) << ", " << entry.servers.front().text() << (entry.automatic ? ", automatique)" : ")") << '\n';
    }
    if (known.empty() && !machine) std::cout << "Aucun VPN enregistré.\n";
}

void show_status(bool machine)
{
    const State now = state();
    const Lock lock = read_lock();
    if (machine) {
        std::cout << "state=" << (now.ready ? "on" : now.active ? "waiting" : "off") << "\nlock=" << lock.enabled << "\nlan=" << lock.lan << '\n';
        if (now.active)
            std::cout << "uuid=" << now.entry.uuid << "\nname=" << now.entry.name << "\nprotocol=" << label(now.entry) << "\nserver=" << now.entry.servers.front().text()
                      << "\nsince=" << since(now.entry) << "\nreceived=" << now.received << "\nsent=" << now.sent << "\nipv4=" << now.entry.ipv4 << "\nipv6=" << now.entry.ipv6 << "\ndns=" << now.entry.dns << '\n';
        return;
    }
    if (now.ready) std::cout << "Connecté à « " << now.entry.name << " » (" << label(now.entry) << ", " << now.entry.servers.front().text() << ")\nReçu : " << size(now.received) << "   Envoyé : " << size(now.sent) << '\n';
    else if (now.active) std::cout << "« " << now.entry.name << " » : en attente du serveur.\n";
    else std::cout << "Non connecté.\n";
    if (const long long start = now.active ? since(now.entry) : 0) std::cout << "Depuis : " << duration(std::time(nullptr) - start) << '\n';
    std::cout << "Blocage sans VPN : " << (lock.enabled ? lock.lan ? "actif (réseau local autorisé)" : "actif" : "inactif") << '\n';
}

int show_speed()
{
    if (state().active) throw Error("Déconnecte d'abord le VPN : la mesure passerait par lui.");
    if (read_lock().enabled) throw Error("Le blocage sans VPN arrête aussi la mesure. Retire-le d'abord.");
    for (const auto &item : by_speed()) {
        std::cout << item.entry.name << " : ";
        if (item.delay < 0) std::cout << "ne répond pas à la mesure\n";
        else std::cout << std::max(1L, std::lround(item.delay)) << " ms\n";
    }
    return 0;
}

int show_trust(bool machine)
{
    const auto now = networks(), list = trusted();
    std::string names;
    bool all = !now.empty();
    for (const auto &network : now) {
        names += (names.empty() ? "" : ", ") + network.name;
        all = all && std::any_of(list.begin(), list.end(), [&](const Network &known) { return known.uuid == network.uuid; });
    }
    if (machine) {
        std::cout << "network=" << names << "\ntrusted=" << all << '\n';
        return 0;
    }
    if (now.empty()) std::cout << "Ce PC n'est relié à aucun réseau.\n";
    else std::cout << names << " : " << (all ? "de confiance, le VPN automatique reste coupé ici.\n" : "pas dans la liste de confiance.\n");
    if (all && read_lock().enabled) std::cout << "Le blocage sans VPN passe avant : il faut quand même le VPN.\n";
    for (const auto &network : list) std::cout << "  " << network.name << '\n';
    return 0;
}

// Answers 6 when something goes around the VPN, so that scripts can use it too.
int show_leaks()
{
    const Leaks found = leaks();
    bool leak = false;
    const auto line = [&](const char *name, bool route, bool tunnel) {
        std::cout << name << " : ";
        if (tunnel) std::cout << "passe par le VPN\n";
        else if (!route) std::cout << "pas de connexion\n";
        else if (found.locked) std::cout << "hors du VPN, bloqué\n";
        else std::cout << "FUITE, passe hors du VPN\n", leak = true;
    };
    line("IPv4", found.route4, found.tunnel4);
    line("IPv6", found.route6, found.tunnel6);
    for (const auto &server : found.dns_inside) std::cout << "DNS " << server << " : passe par le VPN\n";
    for (const auto &server : found.dns_outside) {
        std::cout << "DNS " << server << (found.locked ? " : hors du VPN, bloqué\n" : " : FUITE, passe hors du VPN\n");
        leak |= !found.locked;
    }
    for (const auto &server : found.dns_local) std::cout << "DNS " << server << " : relais local, non vérifiable ici\n";
    return leak ? 6 : 0;
}

// The only command that talks to a website, and only when it is asked to.
int show_address()
{
    const auto result = run({"curl", "--silent", "--fail", "--proto", "=https", "--max-time", "8", "--max-filesize", "200", "https://icanhazip.com"});
    int family = 0;
    const std::string text = trim(result.out);
    if (!result.ok() || !address(text, family)) throw Error("L'adresse publique n'a pas pu être vérifiée.");
    std::cout << text << '\n';
    return 0;
}

// The full path matters: sudo must run our program, not one of the same name.
void need_root(char **argv)
{
    if (geteuid() == 0) return;
    std::vector<char *> command = {const_cast<char *>("sudo"), const_cast<char *>("--"), const_cast<char *>("/usr/bin/nexora-vpn")};
    for (char **argument = argv + 1; *argument; argument++) command.push_back(*argument);
    command.push_back(nullptr);
    execvp("sudo", command.data());
    throw Error("Cette action demande les droits d'administrateur.");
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
    const auto expect = [&](std::size_t low, std::size_t high) {
        if (arguments.size() < low || arguments.size() > high) throw Error(help, 2);
    };

    if (command == "list" || command == "status") {
        const bool machine = take(arguments, "--machine");
        expect(0, 0);
        command == "list" ? show_list(machine) : show_status(machine);
        return 0;
    }
    if (command == "check") return expect(0, 0), show_leaks();
    if (command == "ip") return expect(0, 0), show_address();
    if (command == "speed") return expect(0, 0), show_speed();
    if (command == "up" && take(arguments, "--fastest")) {
        expect(0, 0);
        const Speed best = connect_fastest();
        std::cout << "Connecté à « " << best.entry.name << " »";
        if (best.delay >= 0) std::cout << ", à " << std::max(1L, std::lround(best.delay)) << " ms";
        std::cout << ".\n";
        return 0;
    }
    if (command == "trust") {
        const bool machine = take(arguments, "--machine");
        expect(0, 2);
        if (arguments.empty()) return show_trust(machine);
        need_root(argv);
        if (arguments.size() == 2 && arguments[0] == "remove") distrust(arguments[1]);
        else if (arguments.size() == 1 && (arguments[0] == "on" || arguments[0] == "off")) trust(arguments[0] == "on");
        else throw Error(help, 2);
        return show_trust(false);
    }
    if (command == "rename") {
        need_root(argv);
        expect(2, 2);
        rename(find(arguments[0]), arguments[1]);
        std::cout << "Nouveau nom enregistré.\n";
        return 0;
    }
    if (command == "up") {
        expect(0, 1);
        const Entry entry = find(arguments.empty() ? "" : arguments[0]);
        connect(entry);
        std::cout << "Connecté à « " << entry.name << " ».\n";
        if (!entry.ipv4) std::cout << "Attention : ce VPN ne protège qu'une partie des adresses, pas tout Internet.\n";
        else if (entry.wireguard() && !entry.ipv6 && !read_lock().enabled) std::cout << "Attention : ce VPN ne couvre pas l'IPv6. Le blocage l'empêche de sortir : nexora-vpn protect on\n";
        if (entry.wireguard() && !entry.dns) std::cout << "Attention : ce VPN ne donne pas de DNS. Vérifie avec : nexora-vpn check\n";
        return 0;
    }
    if (command == "down") {
        expect(0, 0);
        disconnect();
        std::cout << "Déconnecté." << (read_lock().enabled ? " Internet reste bloqué : le blocage sans VPN est actif." : "") << '\n';
        return 0;
    }
    if (command == "import") {
        need_root(argv);
        const std::string name = option(arguments, "--name");
        Credentials credentials;
        credentials.user = option(arguments, "--user");
        expect(1, 200);
        if (arguments.size() > 1 && !name.empty()) throw Error("Un nom ne va qu'avec un seul fichier.", 2);
        for (auto &path : arguments) path = std::filesystem::absolute(path).string();
        // Asked once for all the files of a provider, and before anything is added.
        if (credentials.user.empty() && std::any_of(arguments.begin(), arguments.end(), asks_password)) {
            // 3 means that a password is missing. The window has its own dialog for it.
            if (!isatty(STDIN_FILENO)) throw Error("Ce VPN demande un nom d'utilisateur et un mot de passe.", 3);
            credentials.user = ask("Nom d'utilisateur du VPN : ", false);
        }
        if (!credentials.user.empty()) credentials.password = ask("Mot de passe du VPN : ", true);
        std::string refused;
        std::size_t good = 0;
        for (const auto &path : arguments) {
            std::vector<std::string> ignored;
            try {
                std::cout << "Ajouté : " << import_profile(path, name, credentials, ignored).name << '\n';
                good++;
            } catch (const Error &error) {
                if (arguments.size() == 1) throw;
                refused += "\n" + std::filesystem::path(path).filename().string() + " : " + error.what();
                continue;
            }
            if (ignored.empty()) continue;
            std::cout << "Lignes ignorées par sécurité ou inutiles ici :";
            for (const auto &item : ignored) std::cout << ' ' << item;
            std::cout << '\n';
        }
        if (!refused.empty()) throw Error(std::to_string(good) + " VPN ajoutés. Fichiers refusés :" + refused);
        return 0;
    }
    if (command == "remove") {
        need_root(argv);
        expect(1, 1);
        const Entry entry = find(arguments[0]);
        remove(entry);
        std::cout << "Supprimé : " << entry.name << '\n';
        return 0;
    }
    if (command == "auto") {
        need_root(argv);
        expect(2, 2);
        if (arguments[1] != "on" && arguments[1] != "off") throw Error(help, 2);
        const Entry entry = find(arguments[0]);
        set_automatic(entry, arguments[1] == "on");
        std::cout << entry.name << (arguments[1] == "on" ? " : connexion automatique.\n" : " : connexion à la demande.\n");
        return 0;
    }
    if (command == "protect") {
        const bool lan = take(arguments, "--lan");
        expect(1, 1);
        need_root(argv);
        if (arguments[0] == "on") {
            protect(lan);
            std::cout << "Blocage actif : sans VPN, rien ne sort vers Internet" << (lan ? ". Le réseau local reste accessible.\n" : ", ni vers le réseau local.\n");
        } else if (arguments[0] == "off") {
            unprotect();
            std::cout << "Blocage retiré : Internet marche aussi sans VPN.\n";
        } else if (arguments[0] == "apply") {
            return restore_protection() ? 0 : 1;
        } else throw Error(help, 2);
        return 0;
    }
    if (command == "event") {
        // Called by NetworkManager, which says which connection it is about.
        const char *uuid = std::getenv("CONNECTION_UUID");
        expect(1, 1);
        if (geteuid() != 0 || !uuid || (arguments[0] != "up" && arguments[0] != "down")) throw Error(help, 2);
        event(arguments[0] == "up", uuid);
        return 0;
    }
    if (command == "dispatch") {
        need_root(argv);
        dispatch();
        return 0;
    }
    throw Error(help, 2);
}

}

int main(int argc, char **argv)
{
    // "nexora-vpn list | head" is not an error.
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
