#include "security/checks.hpp"

#include "common/text.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <glib.h>
#include <set>

namespace nexora::security {

namespace {

const std::array<const char *, 5> names = {"good", "info", "unknown", "attention", "critical"};

bool starts(const std::string &text, const char *with) { return text.rfind(with, 0) == 0; }
bool has(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }

std::string join(const std::vector<std::string> &items, std::size_t limit = 8)
{
    std::string result;
    for (std::size_t i = 0; i < items.size() && i < limit; i++) result += (i ? ", " : "") + items[i];
    if (items.size() > limit) result += "… (" + std::to_string(items.size()) + " en tout)";
    return result;
}

std::string days(long long count) { return count <= 0 ? "aujourd'hui" : count == 1 ? "hier" : "il y a " + std::to_string(count) + " jours"; }

// pacman writes [2026-12-23T10:54:00+0100] in front of each line.
long long log_time(const std::string &line)
{
    const auto end = line.find(']');
    if (line.empty() || line.front() != '[' || end == std::string::npos) return 0;
    GDateTime *date = g_date_time_new_from_iso8601(line.substr(1, end - 1).c_str(), nullptr);
    if (!date) return 0;
    const long long result = g_date_time_to_unix(date);
    g_date_time_unref(date);
    return result;
}

}

std::vector<Socket> parse_sockets(const std::string &text)
{
    std::vector<Socket> result;
    for (const auto &line : lines(text)) {
        const auto parts = words(line);
        if (parts.size() < 5) continue;
        const auto colon = parts[4].rfind(':');
        Socket socket;
        if (colon == std::string::npos || !number(std::string_view(parts[4]).substr(colon + 1), 1, 65535, socket.port)) continue;
        std::string host = parts[4].substr(0, colon);
        host = host.substr(0, host.find('%'));
        socket.protocol = parts[0];
        // Listening on the PC itself only is harmless: nobody else can reach it.
        socket.exposed = !starts(host, "127.") && host != "[::1]" && !starts(host, "[::ffff:127.");
        const auto name = line.find("((\"");
        if (name != std::string::npos) socket.program = line.substr(name + 3, line.find('"', name + 3) - name - 3);
        result.push_back(socket);
    }
    return result;
}

// Reads the rules that the kernel really has. A service that says "active" proves
// nothing: its rules can have been removed since.
Check check_firewall(const std::string &rules, const std::vector<Socket> &sockets)
{
    Check check {"firewall", "Pare-feu", Level::unknown, "", ""};
    if (rules.empty() && sockets.empty()) {
        check.text = "Les règles n'ont pas pu être lues.";
        return check;
    }
    bool closed = false, ours = false;
    std::vector<std::string> open;
    for (const auto &raw : lines(rules)) {
        const std::string line = trim(raw);
        if (starts(line, "table ")) ours = starts(line, "table inet nexora {");
        if (has(line, "hook input") && has(line, "policy drop")) closed = true;
        if (!ours || !(starts(line, "tcp dport ") || starts(line, "udp dport ")) || !has(line, " accept")) continue;
        const auto parts = words(line);
        const auto dash = parts[2].find('-');
        long first = 0, last = 0;
        if (!number(parts[2].substr(0, dash), 1, 65535, first)) continue;
        if (dash == std::string::npos || !number(parts[2].substr(dash + 1), 1, 65535, last)) last = first;
        std::set<std::string> programs;
        for (const auto &socket : sockets)
            if (socket.exposed && socket.protocol == parts[0] && socket.port >= first && socket.port <= last && !socket.program.empty()) programs.insert(socket.program);
        std::string text = parts[2] + "/" + parts[0];
        if (!programs.empty()) text += " (" + join({programs.begin(), programs.end()}) + ")";
        open.push_back(text);
    }
    if (closed) {
        check.level = open.empty() ? Level::good : Level::info;
        check.text = "Personne ne peut se connecter à ce PC depuis le réseau." ;
        if (!open.empty()) check.text = "Ce qui entre est bloqué, sauf les ports que tu as ouverts : " + join(open) + ". Ferme ceux qui ne servent plus.";
        return check;
    }
    if (has(rules, "table inet firewalld")) {
        check.text = "firewalld est installé. NEXORA ne sait pas vérifier ses règles : regarde dans ses propres réglages.";
        return check;
    }
    std::set<std::string> reachable;
    for (const auto &socket : sockets)
        if (socket.exposed && socket.protocol == "tcp") reachable.insert((socket.program.empty() ? "programme inconnu" : socket.program) + " (port " + std::to_string(socket.port) + ")");
    check.level = reachable.empty() ? Level::attention : Level::critical;
    check.text = "Le pare-feu est éteint.";
    if (!reachable.empty()) check.text += " Ces programmes sont joignables par les autres appareils du réseau : " + join({reachable.begin(), reachable.end()}) + ".";
    check.action = "firewall-on";
    return check;
}

Check check_updates(const std::string &log, long long now, bool kernel_present)
{
    Check check {"updates", "Mises à jour", Level::unknown, "La date de la dernière mise à jour est inconnue.", "update"};
    long long last = 0, first = 0;
    for (const auto &line : lines(log)) {
        if (!first) first = log_time(line);
        if (has(line, "starting full system upgrade")) last = log_time(line);
    }
    // pacman replaces the modules of the running kernel: until the restart, a new
    // USB stick or printer may not work, and the old kernel is still the one in use.
    if (!kernel_present) {
        check.level = Level::attention;
        check.text = "Le noyau a été mis à jour, mais le PC utilise encore l'ancien. Redémarre le PC.";
        check.action.clear();
        return check;
    }
    // A fresh installation has the packages of that day, without any upgrade yet.
    const long long from = last ? last : first;
    if (!from) return check;
    const long long age = std::max(0LL, (now - from) / 86400);
    check.level = age > 90 ? Level::critical : age > 30 ? Level::attention : Level::good;
    check.text = (last ? "Dernière mise à jour : " : "Système installé ") + days(age) + ".";
    if (age > 30) check.text += " Les failles corrigées depuis sont encore ouvertes sur ce PC.";
    if (check.level == Level::good) check.action.clear();
    return check;
}

Check check_packages(const std::string &general, const std::map<std::string, std::string> &repositories, int foreign)
{
    Check check {"packages", "Origine des logiciels", Level::good, "", ""};
    static const std::set<std::string> known = {"core", "extra", "multilib", "nexora"};
    const auto weak = [](const std::string &level) { return has(level, "PackageNever") || has(level, "PackageOptional") || has(level, "PackageTrustAll"); };
    if (!has(general, "PackageRequired") && !weak(general)) {
        check.level = Level::unknown;
        check.text = "Les réglages de pacman n'ont pas pu être lus.";
        return check;
    }
    std::vector<std::string> unsafe, others;
    if (weak(general)) unsafe.push_back("réglage général");
    for (const auto &[name, level] : repositories) {
        if (weak(level)) unsafe.push_back(name);
        if (!known.count(name)) others.push_back(name);
    }
    if (!unsafe.empty()) {
        check.level = Level::critical;
        check.text = "La signature des paquets n'est plus obligatoire (" + join(unsafe) + ") : un faux paquet pourrait être installé. Remets « SigLevel = Required DatabaseOptional » dans /etc/pacman.conf.";
        return check;
    }
    check.text = "Chaque paquet doit être signé pour être installé.";
    if (!others.empty()) check.text += " Dépôts ajoutés en plus des officiels : " + join(others) + ".";
    if (foreign > 0) check.text += " " + std::to_string(foreign) + (foreign > 1 ? " paquets ne viennent" : " paquet ne vient") + " d'aucun dépôt (AUR ou fichier), donc pas de mise à jour avec le reste.";
    if (!others.empty() || foreign > 0) check.level = Level::info;
    return check;
}

Check check_accounts(const std::string &passwd, const std::string &shadow, const std::string &sudoers)
{
    Check check {"accounts", "Comptes", Level::unknown, "Il faut les droits d'administrateur pour vérifier les comptes.", ""};
    if (passwd.empty() || shadow.empty()) return check;
    bool twin = false, empty = false, free = false;
    for (const auto &line : lines(passwd)) {
        const auto name = line.find(':'), password = line.find(':', name + 1);
        if (name == std::string::npos || password == std::string::npos) continue;
        if (line.compare(password + 1, 2, "0:") == 0 && line.substr(0, name) != "root") twin = true;
    }
    // "name::": nothing between the two signs means that no password is asked. A
    // "!" or "*" there closes the account instead.
    for (const auto &line : lines(shadow)) empty |= has(line, "::") && line.find("::") == line.find(':');
    for (const auto &line : lines(sudoers)) free |= !trim(line).empty() && trim(line).front() != '#' && has(line, "NOPASSWD");
    // No name in the text: anybody in front of the screen can read this window.
    if (twin || empty) {
        check.level = Level::critical;
        check.text = empty ? "Un compte n'a pas de mot de passe. Pour voir lequel : sudo passwd -Sa | grep NP" : "Un autre compte que root a tous les droits. Pour voir lequel : awk -F: '$3 == 0' /etc/passwd";
    } else if (free) {
        check.level = Level::attention;
        check.text = "Un réglage de sudo donne les droits d'administrateur sans mot de passe. Pour le trouver : sudo grep -r NOPASSWD /etc/sudoers /etc/sudoers.d";
    } else {
        check.level = Level::good;
        check.text = "Tous les comptes ouverts ont un mot de passe, et sudo le demande.";
    }
    return check;
}

Check check_disk(const std::vector<std::pair<std::string, std::string>> &mounts, bool laptop)
{
    Check check {"disk", "Chiffrement du disque", Level::unknown, "Le disque du système n'a pas pu être identifié.", ""};
    std::vector<std::string> clear;
    for (const auto &[place, types] : mounts) {
        if (types.empty()) return check;
        if (!has(types, "crypt")) clear.push_back(place == "/" ? "le système" : place);
    }
    if (mounts.empty()) return check;
    if (clear.empty()) {
        check.level = Level::good;
        check.text = "Sans le mot de passe du disque, tes fichiers sont illisibles quand le PC est éteint.";
        return check;
    }
    check.level = laptop ? Level::attention : Level::info;
    check.text = "Non chiffré : " + join(clear) + ". Si " + (laptop ? "ce portable" : "ce PC") + " est volé, tes fichiers peuvent être lus. Le chiffrement se choisit pendant l'installation.";
    return check;
}

Check check_apparmor(const std::string &enabled, const std::string &profiles, int denied)
{
    Check check {"apparmor", "AppArmor", Level::info, "", ""};
    if (trim(enabled) != "Y") {
        check.text = "Protection en plus, éteinte pour l'instant : elle limite ce que certains programmes peuvent toucher, même s'ils sont piratés.";
        check.action = "apparmor-on";
        return check;
    }
    int enforced = 0, watched = 0;
    for (const auto &line : lines(profiles)) {
        enforced += has(line, "(enforce)");
        watched += has(line, "(complain)");
    }
    if (!enforced) {
        check.level = profiles.empty() ? Level::unknown : Level::attention;
        check.text = profiles.empty() ? "AppArmor est en marche, mais ses profils n'ont pas pu être lus." : "AppArmor est en marche, mais aucun programme n'est limité.";
        return check;
    }
    check.level = Level::good;
    check.text = std::to_string(enforced) + " profils appliqués, " + std::to_string(watched) + " en observation. Les autres programmes ne sont pas limités.";
    if (denied > 0) check.text += " Actions refusées depuis 7 jours : " + std::to_string(denied) + ".";
    return check;
}

Check check_services(const std::string &failed)
{
    Check check {"services", "Services", Level::good, "Aucun service n'est en panne.", ""};
    std::vector<std::string> broken;
    for (const auto &line : lines(failed)) {
        const auto parts = split(line, ' ');
        if (!parts.empty()) broken.push_back(parts.front());
    }
    if (broken.empty()) return check;
    check.level = Level::attention;
    check.text = "En panne : " + join(broken) + ". Pour comprendre : systemctl status " + broken.front();
    return check;
}

Check check_logins(const std::string &journal, long long now)
{
    Check check {"logins", "Mots de passe refusés", Level::good, "Aucun depuis 7 jours.", ""};
    int total = 0, recent = 0;
    std::map<std::string, int> places;
    for (const auto &line : lines(journal)) {
        const auto at = line.find("pam_unix(");
        if (at == std::string::npos) continue;
        total++;
        recent += now - std::atoll(line.c_str()) < 86400;
        // Only where it happened. People sometimes type their password as the name,
        // so the names in the journal must not end up on the screen.
        places[line.substr(at + 9, line.find_first_of(":)", at) - at - 9)]++;
    }
    if (!total) return check;
    std::vector<std::string> list;
    for (const auto &[place, count] : places) list.push_back(place + " : " + std::to_string(count));
    check.level = recent >= 10 ? Level::attention : Level::info;
    check.text = std::to_string(total) + " depuis 7 jours, dont " + std::to_string(recent) + " depuis hier (" + join(list) + ").";
    check.text += recent >= 10 ? " C'est beaucoup : si ce n'est pas toi, change ton mot de passe." : " Quelques fautes de frappe sont normales.";
    return check;
}

Check check_boot(bool uefi, const std::string &variable)
{
    Check check {"boot", "Secure Boot", Level::info, "Ce PC démarre en mode BIOS : Secure Boot n'existe pas dans ce mode.", ""};
    if (!uefi) return check;
    // Four bytes of attributes, then the value.
    if (variable.size() < 5) {
        check.text = "Ce PC n'indique pas l'état de Secure Boot.";
        check.level = Level::unknown;
    } else if (variable[4] == 1) {
        check.level = Level::good;
        check.text = "Activé : le PC refuse de démarrer un système qui n'est pas signé.";
    } else check.text = "Désactivé. NEXORA ne le prend pas encore en charge : laisse-le ainsi, sinon le PC ne démarre plus.";
    return check;
}

Check check_usb(int devices, bool blocking, int refused)
{
    const std::string count = std::to_string(devices) + (devices > 1 ? " appareils branchés." : " appareil branché.");
    if (!blocking) return {"usb", "Appareils USB", Level::info, count + " Les clés inconnues ne sont pas bloquées : ne branche pas une clé trouvée.", "usb"};
    return {"usb", "Appareils USB", Level::good, count + " Les clés inconnues sont bloquées" + (refused ? ", dont " + std::to_string(refused) + " en ce moment." : "."), "usb"};
}

// These change by themselves on every healthy system. Only the change that we
// expect is left out: anything else on them is still reported.
static bool expected(const std::string &file, const std::string &why)
{
    if (file == "/usr/lib/vlc/plugins/plugins.dat") return true;
    return file == "/var/log/journal" && (starts(why, "GID") || starts(why, "Permissions"));
}

Integrity parse_integrity(const std::string &text)
{
    std::set<std::string> changed, rights, missing;
    for (const auto &line : lines(text)) {
        // Settings files are meant to be edited: pacman lists them as "backup file".
        if (!starts(line, "warning: ")) continue;
        const auto path = line.find(": /"), reason = line.rfind(" (");
        if (path == std::string::npos || reason == std::string::npos || reason < path) continue;
        const std::string file = line.substr(path + 2, reason - path - 2), why = line.substr(reason + 2);
        if (expected(file, why)) continue;
        if (starts(why, "No such file")) missing.insert(file);
        else if (has(why, "checksum") || starts(why, "Size") || starts(why, "Symlink") || starts(why, "File type")) changed.insert(file);
        else if (starts(why, "UID") || starts(why, "GID") || starts(why, "Permissions")) rights.insert(file);
    }
    return {{changed.begin(), changed.end()}, {rights.begin(), rights.end()}, {missing.begin(), missing.end()}};
}

Level worst(const std::vector<Check> &checks)
{
    // Extra information is not a problem: it must not turn the whole PC orange.
    Level result = checks.empty() ? Level::unknown : Level::good;
    for (const auto &check : checks)
        if (check.level != Level::info) result = std::max(result, check.level);
    return result;
}

// Never "your PC is safe": no tool can know that.
std::string headline(Level level)
{
    switch (level) {
    case Level::critical: return "Critique : à corriger maintenant";
    case Level::attention: return "Attention : quelque chose est à regarder";
    case Level::unknown: return "Vérification incomplète";
    default: return "Rien à signaler";
    }
}

std::string to_machine(const std::vector<Check> &checks)
{
    std::string result;
    for (const auto &check : checks) {
        std::string text = check.text;
        for (char &c : text)
            if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
        result += check.id + "\t" + names[static_cast<std::size_t>(check.level)] + "\t" + check.title + "\t" + text + "\t" + check.action + "\n";
    }
    return result;
}

std::vector<Check> from_machine(const std::string &text)
{
    std::vector<Check> result;
    for (const auto &line : lines(text)) {
        std::vector<std::string> parts;
        std::string rest = line;
        for (std::size_t at; (at = rest.find('\t')) != std::string::npos; rest.erase(0, at + 1)) parts.push_back(rest.substr(0, at));
        parts.push_back(rest);
        if (parts.size() != 5) continue;
        const auto level = std::find(names.begin(), names.end(), parts[1]);
        result.push_back({parts[0], parts[2], level == names.end() ? Level::unknown : static_cast<Level>(level - names.begin()), parts[3], parts[4]});
    }
    return result;
}

std::string to_text(const std::vector<Check> &checks)
{
    static const std::array<const char *, 5> marks = {"Normal", "Info", "Non vérifié", "ATTENTION", "CRITIQUE"};
    std::string result = headline(worst(checks)) + "\n\n";
    for (const auto &check : checks) result += "[" + std::string(marks[static_cast<std::size_t>(check.level)]) + "] " + check.title + "\n    " + check.text + "\n";
    return result;
}

}
