#include "security/alerts.hpp"

#include "common/process.hpp"
#include "common/text.hpp"
#include "security/usb.hpp"
#include "shield/words.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <glib.h>
#include <unistd.h>

namespace nexora::security {

namespace fs = std::filesystem;

namespace {

bool has(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }
bool starts(const std::string &text, const char *with) { return text.rfind(with, 0) == 0; }

std::string between(const std::string &text, const std::string &before, const char *stop)
{
    const auto at = text.find(before);
    if (at == std::string::npos) return "";
    const auto begin = at + before.size();
    return text.substr(begin, text.find_first_of(stop, begin) - begin);
}

fs::path silence() { return fs::path(g_get_user_config_dir()) / "nexora" / "security-alerts-off"; }

}

// Whether the same alert was already given a moment ago.
bool Watcher::again(const std::string &what, long long now, long long pause)
{
    const auto found = last_.find(what);
    if (found != last_.end() && now - found->second < pause) return true;
    last_[what] = now;
    return false;
}

// A line looks like "1703330000.123456 my-pc sudo[812]: message".
std::optional<Alert> Watcher::see(const std::string &line)
{
    const auto host = line.find(' '), name = host == std::string::npos ? host : line.find(' ', host + 1);
    const auto colon = name == std::string::npos ? name : line.find(": ", name);
    if (colon == std::string::npos) return {};
    const long long now = std::atoll(line.c_str());
    const std::string sender = line.substr(name + 1, line.find_first_of("[:", name) - name - 1), message = line.substr(colon + 2);
    const auto alert = [now](const char *id, Level level, std::string title, std::string text) { return Alert {id, level, std::move(title), std::move(text), now}; };

    if (sender == "nexora-usb" && starts(message, "usb-blocked: "))
        return alert("usb", Level::attention, "Clé USB bloquée", harmless(message.substr(13), 64) + ". Si elle est à toi, tu peux l'autoriser dans NEXORA Security.");
    if (sender == "nexora-usb" && starts(message, "usb-failed: "))
        return alert("usb", Level::critical, "Clé USB non bloquée", "Le blocage n'a pas marché. Débranche la clé si tu ne la connais pas.");
    if (sender == "nexora-firewall" && message == "firewall-off")
        return alert("firewall", Level::critical, "Pare-feu éteint", "Les autres appareils du réseau peuvent joindre ce PC. Si ce n'est pas toi, rallume-le dans NEXORA Security.");

    // Somebody pressed "disconnect" just before: nothing to say.
    if (sender == "nexora-vpn" && message == "vpn-asked") {
        last_["vpn asked"] = now;
        return {};
    }
    if (sender == "nexora-vpn" && starts(message, "vpn-down: ")) {
        const auto asked = last_.find("vpn asked");
        if (asked != last_.end() && now - asked->second <= 20) return {};
        return alert("vpn", Level::attention, "Le VPN s'est coupé", "« " + harmless(message.substr(10), 64) + " » n'est plus connecté.");
    }

    if (sender == "nexora-shield" && starts(message, "shield-alert: ")) {
        const auto kind = shield::kind_of(between(message, " kind=", " "));
        const long user = std::atol(between(message, " user=", " ").c_str());
        // What happens to another account is for that account, or for its administrator.
        if (!kind || (user >= 1000 && static_cast<uid_t>(user) != getuid())) return {};
        const auto file = [&](const char *name) { return shield::from_uri(between(message, name, " ")); };
        std::string text = shield::sentence(*kind, file(" program="), file(" about="), static_cast<unsigned>(std::atol(between(message, " files=", " ").c_str())), has(message, " kept=1 "));
        const bool paused = has(message, " state=paused ");
        if (paused) text += " Il est en pause : décide dans NEXORA Antivirus.";
        return alert("shield", paused || *kind == shield::Kind::known ? Level::critical : Level::attention, shield::title(*kind), text);
    }

    if (has(message, "apparmor=\"DENIED\"")) {
        // A program that is refused once usually tries again a hundred times.
        const std::string profile = harmless(between(message, "profile=\"", "\""), 80), file = harmless(between(message, " name=\"", "\""), 80);
        if (again("apparmor " + profile, now, 3600)) return {};
        return alert("apparmor", Level::attention, "Action refusée par AppArmor", "Programme : " + (profile.empty() ? "inconnu" : profile) + (file.empty() ? "" : ". Demande : " + file) + ".");
    }

    // The names in these lines are left out: people type passwords there by mistake.
    if (has(message, "pam_faillock(") && has(message, "account temporarily locked")) {
        if (again("locked", now, 600)) return {};
        return alert("logins", Level::attention, "Compte bloqué quelques minutes", "Trop de mots de passe refusés. Le bon mot de passe sera refusé aussi pendant ce temps.");
    }
    if (has(message, "pam_unix(") && has(message, "authentication failure")) {
        long more = 1;
        const auto count = words(message.substr(message.find("pam_unix(")));
        if (count.size() > 2 && count[2] == "more" && !number(count[1], 1, 100, more)) more = 1;
        for (long i = 0; i < more; i++) refused_.push_back(now);
        while (!refused_.empty() && now - refused_.front() > 600) refused_.pop_front();
        if (refused_.size() < 5 || again("logins", now, 600)) return {};
        return alert("logins", Level::attention, "Mots de passe refusés", std::to_string(refused_.size()) + " essais refusés en moins de 10 minutes.");
    }

    if (sender == "useradd" && starts(message, "new user: name="))
        return alert("accounts", Level::attention, "Nouveau compte créé", "Compte : " + harmless(between(message, "name=", ",")) + ".");
    if ((sender == "useradd" || sender == "usermod" || sender == "gpasswd") && !has(message, "shadow group") && (has(message, "to group 'wheel'") || has(message, "to group wheel"))) {
        const std::string user = harmless(has(message, "add '") ? between(message, "add '", "'") : between(message, "user ", " "));
        return alert("accounts", Level::attention, "Nouvel administrateur", "Le compte " + user + " peut maintenant tout changer sur ce PC.");
    }
    return {};
}

std::string alerts_to_text(const std::vector<Alert> &alerts)
{
    if (alerts.empty()) return "Aucune alerte depuis 7 jours.\n";
    std::string text;
    // The latest one first.
    for (auto item = alerts.rbegin(); item != alerts.rend(); ++item) {
        GDateTime *date = g_date_time_new_from_unix_local(item->when);
        char *shown = date ? g_date_time_format(date, "%d/%m %H:%M") : nullptr;
        text += std::string(shown ? shown : "?") + (item->level == Level::critical ? "  [Critique] " : "  [Attention] ") + item->title + " : " + item->text + "\n";
        g_free(shown);
        if (date) g_date_time_unref(date);
    }
    return text;
}

// The journal does the sorting, so this program sleeps until something matters.
std::vector<std::string> journal_command()
{
    return {"journalctl", "--quiet", "--no-pager", "--output=short-unix",
            "--grep=pam_unix\\(.*authentication failure|account temporarily locked|apparmor=\"DENIED\"|^usb-(blocked|failed): |^firewall-off$|^vpn-(asked$|down: )|^shield-alert: |^new user: name=|to group '?wheel",
            "SYSLOG_FACILITY=4", "SYSLOG_FACILITY=10", "+", "_TRANSPORT=kernel", "+", "_TRANSPORT=audit"};
}

bool alerts_enabled()
{
    std::error_code problem;
    return !fs::exists(silence(), problem);
}

void enable_alerts(bool yes)
{
    std::error_code problem;
    if (yes) fs::remove(silence(), problem);
    else {
        fs::create_directories(silence().parent_path(), problem);
        std::ofstream(silence()) << "";
    }
    if (alerts_enabled() != yes) throw Error("Le réglage n'a pas pu être enregistré.");
}

// Arch Linux lets administrators (group wheel) read the whole journal. The others
// only see their own lines: the kernel is not in there.
bool journal_readable()
{
    return !trim(run({"journalctl", "--quiet", "--no-pager", "--lines=1", "--output=cat", "_TRANSPORT=kernel"}).out).empty();
}

std::vector<Alert> past_alerts()
{
    if (!journal_readable()) throw Error("Non vérifié : ce compte n'a pas le droit de lire le journal du système. Il faut un compte administrateur.", 4);
    auto command = journal_command();
    command.insert(command.begin() + 1, "--since=-7d");
    const auto found = run(command);
    if (!found.ok() && !trim(found.err).empty()) throw Error("Le journal n'a pas pu être lu : l'historique manque.", 4);
    Watcher watcher;
    std::vector<Alert> result;
    for (const auto &line : lines(found.out))
        if (auto alert = watcher.see(line)) result.push_back(std::move(*alert));
    return result;
}

}
