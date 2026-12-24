#include "common/process.hpp"
#include "common/text.hpp"
#include "security/alerts.hpp"
#include "security/checks.hpp"
#include "security/usb.hpp"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <grp.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <syslog.h>
#include <unistd.h>

using namespace nexora;
using namespace nexora::security;
namespace fs = std::filesystem;

namespace {

const char *const help =
    "NEXORA Security : vérifie les protections de ce PC.\n"
    "\n"
    "  nexora-security status                 l'état, vérifié point par point\n"
    "  nexora-security updates                mises à jour et failles connues (Internet)\n"
    "  nexora-security integrity              fichiers du système modifiés\n"
    "  nexora-security scan FICHIER...        analyse antivirus, ne supprime rien\n"
    "  nexora-security antivirus install      installe ClamAV et ses signatures\n"
    "  nexora-security antivirus update       met à jour les signatures\n"
    "  nexora-security firewall on|off        allume ou éteint le pare-feu\n"
    "  nexora-security firewall allow|deny PORT/PROTOCOLE   (ou kdeconnect, pour le téléphone)\n"
    "  nexora-security apparmor on|off        au prochain démarrage\n"
    "  nexora-security usb                    clés USB branchées et autorisées\n"
    "  nexora-security usb on|off             bloque les clés USB inconnues\n"
    "  nexora-security usb allow|forget CLE   autorise une clé, ou l'oublie\n"
    "  nexora-security alerts                 alertes des 7 derniers jours\n"
    "  nexora-security alerts on|off          alertes en direct sur le bureau\n";

const fs::path signatures = "/var/lib/clamav";

std::string read(const fs::path &path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

bool root() { return geteuid() == 0; }

void need_root(char **argv)
{
    if (root()) return;
    std::vector<char *> command = {const_cast<char *>("sudo"), const_cast<char *>("--"), const_cast<char *>("/usr/bin/nexora-security")};
    for (char **argument = argv + 1; *argument; argument++) command.push_back(*argument);
    command.push_back(nullptr);
    execvp("sudo", command.data());
    throw Error("Cette action demande les droits d'administrateur.");
}

Check firewall()
{
    const auto rules = run({"nft", "list", "ruleset"}), sockets = run({"ss", "-Hlntup"});
    if (!rules.ok() || !sockets.ok()) return {"firewall", "Pare-feu", Level::unknown, "Il faut les droits d'administrateur pour lire les règles.", ""};
    // An empty list of rules is an answer too: the firewall is off.
    return check_firewall(rules.out + "\n", parse_sockets(sockets.out));
}

Check updates()
{
    utsname system {};
    uname(&system);
    std::error_code problem;
    const bool present = fs::exists(fs::path("/usr/lib/modules") / system.release / "kernel", problem);
    return check_updates(read("/var/log/pacman.log"), std::time(nullptr), present || problem);
}

Check packages()
{
    std::map<std::string, std::string> repositories;
    for (const auto &name : lines(run({"pacman-conf", "--repo-list"}).out)) repositories[name] = run({"pacman-conf", "--repo=" + name, "SigLevel"}).out;
    return check_packages(run({"pacman-conf", "SigLevel"}).out, repositories, static_cast<int>(lines(run({"pacman", "-Qmq"}).out).size()));
}

Check accounts()
{
    std::string sudoers = read("/etc/sudoers");
    std::error_code problem;
    for (const auto &item : fs::directory_iterator("/etc/sudoers.d", problem)) sudoers += "\n" + read(item.path());
    return check_accounts(read("/etc/passwd"), read("/etc/shadow"), sudoers);
}

bool laptop()
{
    std::error_code problem;
    for (const auto &item : fs::directory_iterator("/sys/class/power_supply", problem))
        if (trim(read(item.path() / "type")) == "Battery" && trim(read(item.path() / "scope")) != "Device") return true;
    return false;
}

Check disk()
{
    std::vector<std::pair<std::string, std::string>> mounts;
    for (const std::string place : {"/", "/home"}) {
        const auto found = run({"findmnt", "--noheadings", "--output", "SOURCE", "--mountpoint", place});
        if (!found.ok()) continue;
        std::string device = lines(found.out).front();
        // Btrfs adds its subvolume: /dev/mapper/root[/@home].
        device = trim(device.substr(0, device.find('[')));
        // From the partition down to the disk: one of the layers has to be "crypt".
        mounts.emplace_back(place, device.rfind("/dev/", 0) == 0 ? run({"lsblk", "--inverse", "--noheadings", "--output", "TYPE", device}).out : "");
    }
    return check_disk(mounts, laptop());
}

int denied()
{
    return static_cast<int>(lines(run({"journalctl", "--quiet", "--since=-7d", "--output=cat", "--grep=apparmor=\"DENIED\"", "_TRANSPORT=kernel", "_TRANSPORT=audit"}).out).size());
}

Check logins()
{
    // Without a journal, "nothing found" would mean nothing.
    std::error_code problem;
    if (fs::is_empty("/var/log/journal", problem) || problem) {
        if (fs::is_empty("/run/log/journal", problem) || problem) return {"logins", "Mots de passe refusés", Level::unknown, "Ce PC ne garde pas de journal.", ""};
    }
    const auto found = run({"journalctl", "--quiet", "--since=-7d", "--output=short-unix", "--grep=authentication failure", "SYSLOG_FACILITY=4", "SYSLOG_FACILITY=10"});
    // journalctl also fails when nothing matches, but then it has nothing to say.
    if (!root() || (!found.ok() && !trim(found.err).empty())) return {"logins", "Mots de passe refusés", Level::unknown, "Il faut les droits d'administrateur pour lire le journal.", ""};
    return check_logins(found.out, std::time(nullptr));
}

Check services()
{
    const auto found = run({"systemctl", "list-units", "--failed", "--plain", "--no-legend"});
    if (!found.ok()) return {"services", "Services", Level::unknown, "systemd ne répond pas.", ""};
    return check_services(found.out);
}

Check boot()
{
    return check_boot(fs::exists("/sys/firmware/efi"), read("/sys/firmware/efi/efivars/SecureBoot-8be4df61-93ca-11d2-aa0d-00e098032b8c"));
}

Check usb()
{
    int count = 0;
    std::error_code problem;
    for (const auto &item : fs::directory_iterator("/sys/bus/usb/devices", problem)) {
        // Hubs (class 09) are part of the PC, and lines without a class are only
        // the functions of a device already counted.
        const std::string kind = trim(read(item.path() / "bDeviceClass"));
        count += !kind.empty() && kind != "09";
    }
    const UsbGuard guard;
    int refused = 0;
    for (const auto &stick : guard.sticks()) refused += stick.blocked;
    return check_usb(count, guard.enabled(), refused);
}

int show_status(bool machine)
{
    std::vector<Check> checks;
    if (fs::exists("/run/archiso"))
        checks.push_back({"live", "Session d'essai", Level::info, "NEXORA tourne depuis la clé : comptes sans mot de passe et disque non chiffré sont normaux ici.", ""});
    checks.push_back(firewall());
    checks.push_back(updates());
    checks.push_back(packages());
    if (!fs::exists("/run/archiso")) {
        checks.push_back(accounts());
        checks.push_back(disk());
    }
    checks.push_back(check_apparmor(read("/sys/module/apparmor/parameters/enabled"), read("/sys/kernel/security/apparmor/profiles"), root() ? denied() : 0));
    checks.push_back(services());
    checks.push_back(logins());
    checks.push_back(boot());
    checks.push_back(usb());
    std::cout << (machine ? to_machine(checks) : to_text(checks));
    if (!machine && !root()) std::cout << "\nPour tout vérifier : sudo nexora-security status\n";
    return 0;
}

int show_updates()
{
    const auto waiting = run({"checkupdates", "--nocolor"});
    // 2 means that nothing is waiting.
    if (!waiting.ok() && waiting.code != 2) throw Error("Les mises à jour n'ont pas pu être vérifiées. Es-tu connecté à Internet ?");
    const auto list = lines(waiting.out);
    std::cout << (list.empty() ? "Aucune mise à jour en attente.\n" : std::to_string(list.size()) + " paquet(s) à mettre à jour. Pour le faire : nexora-update\n");
    const auto known = run({"arch-audit", "--color", "never"});
    if (known.code == 127) std::cout << "\nLes failles connues ne sont pas vérifiées : arch-audit n'est pas installé.\n";
    else if (!known.ok()) std::cout << "\nLa liste des failles connues n'a pas pu être téléchargée.\n";
    else if (trim(known.out).empty()) std::cout << "\nAucune faille connue dans la liste d'Arch Linux pour les paquets installés.\n";
    else std::cout << "\nFailles connues d'Arch Linux dans les paquets installés. Certaines n'ont pas encore de correction :\n\n" << known.out;
    return list.empty() ? 0 : 6;
}

void show(const char *title, const std::vector<std::string> &files)
{
    if (files.empty()) return;
    std::cout << title << " (" << files.size() << ") :\n";
    for (std::size_t i = 0; i < files.size() && i < 40; i++) std::cout << "  " << files[i] << '\n';
    if (files.size() > 40) std::cout << "  … et " << files.size() - 40 << " autres\n";
    std::cout << '\n';
}

// Arch gives this program the group "utmp" at every start, after its package is
// installed. Exactly these rights are normal. With any others it could give
// away all rights, so it stays in the list.
bool normal_utempter()
{
    struct stat file {};
    const group *const utmp = getgrnam("utmp");
    return utmp && lstat("/usr/lib/utempter/utempter", &file) == 0 && S_ISREG(file.st_mode)
        && (file.st_mode & 07777) == 02755 && file.st_uid == 0 && file.st_gid == utmp->gr_gid;
}

int show_integrity()
{
    const auto found = run({"pacman", "-Qkk"});
    if (found.out.empty()) throw Error("pacman n'a pas pu vérifier les fichiers.");
    Integrity result = parse_integrity(found.out + "\n" + found.err);
    if (normal_utempter()) std::erase(result.rights, "/usr/lib/utempter/utempter");
    show("Fichiers dont le contenu a changé", result.changed);
    show("Fichiers dont les droits ont changé", result.rights);
    show("Fichiers manquants", result.missing);
    const bool clean = result.changed.empty() && result.rights.empty() && result.missing.empty();
    if (clean) std::cout << "Les fichiers des paquets installés sont tous comme à l'installation.\n";
    else std::cout << "Un fichier de cette liste n'est pas forcément dangereux : un réglage ou un programme a pu le modifier.\nPour savoir à quel paquet il appartient : pacman -Qo FICHIER. Réinstaller ce paquet le remet à neuf.\n";
    std::cout << "\nLimite : la comparaison utilise des informations gardées sur ce PC. Un pirate qui a tous les droits pourrait les changer aussi.\n";
    return clean ? 0 : 6;
}

// The most recent signature file, or nothing.
fs::file_time_type newest(bool &found)
{
    fs::file_time_type result {};
    std::error_code problem;
    found = false;
    for (const auto &item : fs::directory_iterator(signatures, problem)) {
        const std::string kind = item.path().extension().string();
        if (kind != ".cvd" && kind != ".cld" && kind != ".ndb") continue;
        result = found ? std::max(result, item.last_write_time()) : item.last_write_time();
        found = true;
    }
    return result;
}

int scan(const std::vector<std::string> &targets)
{
    std::vector<std::string> command = {"clamscan", "--recursive", "--infected", "--no-summary"};
    for (const auto &target : targets) {
        std::error_code problem;
        const fs::path path = fs::absolute(target, problem);
        if (problem || !fs::exists(path, problem)) throw Error("Introuvable : " + target);
        command.push_back(path.string());
    }
    if (access("/usr/bin/clamscan", X_OK) != 0) throw Error("L'antivirus n'est pas installé : sudo nexora-security antivirus install", 3);
    bool found = false;
    const auto age = std::chrono::duration_cast<std::chrono::hours>(fs::file_time_type::clock::now() - newest(found)).count() / 24;
    if (!found) throw Error("Les signatures de virus manquent : sudo nexora-security antivirus update", 3);
    // The signatures take more than 1 GB once loaded. Better to say no than to
    // freeze a small PC.
    long free = 0;
    for (const auto &line : lines(read("/proc/meminfo")))
        if (line.rfind("MemAvailable:", 0) == 0) number(split(line, ' ').at(1), 0, 1L << 40, free);
    if (free < 1300000) throw Error("Pas assez de mémoire libre : l'analyse demande environ 1,3 Go. Ferme des programmes, puis réessaie.");

    const auto result = run(command);
    std::vector<std::string> suspects;
    for (const auto &line : lines(result.out))
        if (line.size() > 6 && line.compare(line.size() - 6, 6, " FOUND") == 0) suspects.push_back(line.substr(0, line.size() - 6));
    if (result.code != 0 && result.code != 1 && suspects.empty()) {
        std::cerr << result.err;
        throw Error("L'analyse n'a pas pu aller au bout. Le résultat n'est pas fiable.");
    }
    if (!suspects.empty()) {
        show("Fichiers suspects", suspects);
        std::cout << "Rien n'a été supprimé. N'ouvre pas ces fichiers. Un antivirus peut aussi se tromper : si le fichier vient d'une source sûre, vérifie avant de l'effacer.\n";
    } else std::cout << "Aucun virus connu trouvé. Un virus récent ou caché peut échapper à l'analyse.\n";
    if (result.code == 2) std::cout << "\nAttention : certains fichiers n'ont pas pu être lus, donc pas analysés.\n";
    if (age > 7) std::cout << "\nAttention : les signatures ont " << age << " jours. Mets-les à jour : sudo nexora-security antivirus update\n";
    return suspects.empty() ? 0 : 6;
}

int antivirus(const std::string &action)
{
    if (action == "install" && access("/usr/bin/clamscan", X_OK) != 0
        && !run({"pacman", "-S", "--needed", "--noconfirm", "clamav"}).ok())
        throw Error("ClamAV n'a pas pu être installé. Mets d'abord le système à jour (nexora-update), puis réessaie.");
    if (access("/usr/bin/freshclam", X_OK) != 0) throw Error("L'antivirus n'est pas installé : sudo nexora-security antivirus install", 3);
    if (!run({"freshclam", "--quiet"}).ok()) throw Error("Les signatures n'ont pas pu être téléchargées. Es-tu connecté à Internet ? Le site limite aussi le nombre d'essais par jour.");
    std::cout << "L'antivirus est prêt et ses signatures sont à jour. Il n'analyse que ce que tu lui demandes.\n";
    return 0;
}

// Hands over to the NEXORA tools, which already check what they are given.
int delegate(const std::string &tool, const std::vector<std::string> &arguments)
{
    std::vector<std::string> command = {"/usr/local/bin/" + tool};
    command.insert(command.end(), arguments.begin(), arguments.end());
    const auto result = run(command);
    std::cout << result.out;
    std::cerr << result.err;
    return result.code;
}

std::string key_advice(const Stick &stick)
{
    if (!stick.key.empty() && stick.key.back() != ':') return "";
    return "Elle n'a pas de numéro de série : toutes les clés du même modèle passeront aussi.\n";
}

int show_usb(bool machine)
{
    const UsbGuard guard;
    const auto sticks = guard.sticks();
    if (machine) {
        std::cout << sticks_to_machine(guard.enabled(), sticks);
        return 0;
    }
    std::cout << (guard.enabled() ? "Les clés USB inconnues sont bloquées.\n" : "Les clés USB ne sont pas bloquées.\n");
    for (const auto &stick : sticks)
        std::cout << "\n" << stick.name << "\n  " << (stick.blocked ? "bloquée" : stick.allowed ? "autorisée" : "branchée, pas dans la liste") << (stick.plugged ? "" : ", pas branchée") << "\n  " << stick.key << "\n";
    return 0;
}

int change_usb(const std::string &action, const std::string &key)
{
    UsbGuard guard;
    umask(022);
    if (action == "on") {
        if (!fs::exists("/usr/lib/udev/rules.d/90-nexora-usb.rules")) throw Error("La règle de blocage manque. Réinstalle le paquet nexora-apps.");
        const auto added = guard.turn_on();
        run({"udevadm", "control", "--reload"});
        std::cout << "Les clés USB inconnues seront bloquées. Claviers et souris ne sont pas concernés.\n";
        for (const auto &stick : added) std::cout << "Déjà branchée, donc autorisée : " << stick.name << "\n";
    } else if (action == "off") {
        guard.turn_off();
        std::cout << "Les clés USB ne sont plus bloquées.\n";
    } else if (action == "allow") {
        const auto stick = guard.allow(key);
        std::cout << "Autorisée : " << stick.name << "\n" << key_advice(stick);
    } else {
        const bool busy = guard.forget(key);
        std::cout << (busy ? "Clé oubliée. Elle sert encore : éjecte-la, elle sera bloquée la prochaine fois.\n" : "Clé oubliée.\n");
    }
    return 0;
}

// Started by udev for a device that has just been plugged in.
int usb_plugged(const std::string &interface)
{
    openlog("nexora-usb", 0, LOG_AUTHPRIV);
    try {
        const std::string name = UsbGuard().plugged(interface);
        if (!name.empty()) syslog(LOG_WARNING, "usb-blocked: %s", name.c_str());
    } catch (const std::exception &) {
        syslog(LOG_ERR, "usb-failed: %s", harmless(interface).c_str());
        return 1;
    }
    return 0;
}

int alerts(const std::string &action)
{
    if (action.empty()) {
        std::cout << alerts_to_text(past_alerts());
        return 0;
    }
    if (action == "watch") return watch_alerts();
    if (action == "state") {
        std::cout << (!alerts_enabled() ? "off\n" : journal_readable() ? "on\n" : "unreadable\n");
        return 0;
    }
    enable_alerts(action == "on");
    std::cout << (action == "on" ? "Les alertes s'affichent sur le bureau.\n" : "Les alertes ne s'affichent plus. L'historique reste disponible.\n");
    return 0;
}

int main_command(int argc, char **argv)
{
    std::vector<std::string> arguments(argv + 1, argv + argc);
    if (arguments.empty() || arguments[0] == "--help" || arguments[0] == "-h") {
        std::cout << help;
        return 0;
    }
    const std::string command = arguments[0];
    arguments.erase(arguments.begin());
    const std::string first = arguments.empty() ? "" : arguments[0];

    if (command == "status" && arguments.empty()) return show_status(false);
    if (command == "status" && arguments.size() == 1 && first == "--machine") return show_status(true);
    if (command == "updates" && arguments.empty()) return show_updates();
    if (command == "integrity" && arguments.empty()) return need_root(argv), show_integrity();
    if (command == "scan" && !arguments.empty()) return scan(arguments);
    if (command == "antivirus" && arguments.size() == 1 && (first == "install" || first == "update")) return need_root(argv), antivirus(first);
    if (command == "firewall" && ((arguments.size() == 1 && (first == "on" || first == "off")) || (arguments.size() == 2 && (first == "allow" || first == "deny"))))
        return need_root(argv), delegate("nexora-firewall", arguments);
    if (command == "apparmor" && arguments.size() == 1 && (first == "on" || first == "off")) return need_root(argv), delegate("nexora-apparmor", arguments);
    if (command == "usb" && arguments.empty()) return show_usb(false);
    if (command == "usb" && arguments.size() == 1 && first == "--machine") return show_usb(true);
    if (command == "usb" && arguments.size() == 1 && (first == "on" || first == "off")) return need_root(argv), change_usb(first, "");
    if (command == "usb" && arguments.size() == 2 && (first == "allow" || first == "forget")) return need_root(argv), change_usb(first, arguments[1]);
    if (command == "usb" && arguments.size() == 2 && first == "plugged") return need_root(argv), usb_plugged(arguments[1]);
    if (command == "alerts" && (arguments.empty() || (arguments.size() == 1 && (first == "on" || first == "off" || first == "state" || first == "watch")))) return alerts(first);
    throw Error(help, 2);
}

}

int main(int argc, char **argv)
{
    std::signal(SIGPIPE, SIG_IGN);
    // As root we only start the programs of the system, whatever the caller had.
    if (root()) setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/bin", 1);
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
