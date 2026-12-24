#include "common/text.hpp"
#include "security/alerts.hpp"
#include "security/checks.hpp"
#include "security/usb.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <unistd.h>

using namespace nexora::security;
namespace fs = std::filesystem;

namespace {

int failed = 0;

void check(const char *name, bool good)
{
    std::cout << (good ? "ok   " : "FAIL ") << name << '\n';
    failed += !good;
}

bool has(const std::string &text, const char *part) { return text.find(part) != std::string::npos; }

const char *const closed =
    "table inet nexora {\n\tchain input {\n\t\ttype filter hook input priority filter; policy drop;\n"
    "\t\tct state established,related accept\n\t\tudp sport 67 udp dport 68 accept\n\t\tip daddr 224.0.0.251 udp dport 5353 accept\n";

const char *const listening =
    "tcp   LISTEN 0      128          0.0.0.0:22        0.0.0.0:*    users:((\"sshd\",pid=1,fd=3))\n"
    "tcp   LISTEN 0      128        127.0.0.1:631       0.0.0.0:*    users:((\"cupsd\",pid=2,fd=3))\n"
    "tcp   LISTEN 0      128            [::1]:631          [::]:*    users:((\"cupsd\",pid=2,fd=4))\n"
    "udp   UNCONN 0      0      127.0.0.53%lo:53        0.0.0.0:*    users:((\"systemd-resolve\",pid=3,fd=4))\n"
    "udp   UNCONN 0      0                  *:1716            *:*    users:((\"kdeconnectd\",pid=4,fd=4))\n";

void firewall()
{
    const auto sockets = parse_sockets(listening);
    check("sockets: all lines are read", sockets.size() == 5);
    check("sockets: only two can be reached", sockets.size() == 5 && sockets[0].exposed && !sockets[1].exposed && !sockets[2].exposed && !sockets[3].exposed && sockets[4].exposed);
    check("firewall: closed", check_firewall(std::string(closed) + "\t}\n}\n", sockets).level == Level::good);
    const auto open = check_firewall(std::string(closed) + "\t\ttcp dport 22 accept\n\t\tudp dport 1714-1764 accept\n\t}\n}\n", sockets);
    check("firewall: open ports are shown with their program", open.level == Level::info && has(open.text, "22/tcp (sshd)") && has(open.text, "1714-1764/udp (kdeconnectd)"));
    const auto off = check_firewall("\n", sockets);
    check("firewall: off with a reachable program is critical", off.level == Level::critical && has(off.text, "sshd (port 22)") && !has(off.text, "cupsd") && off.action == "firewall-on");
    check("firewall: off with nothing listening", check_firewall("\n", {}).level == Level::attention);
    check("firewall: the lock of the VPN is not a firewall", check_firewall("table inet nexora_vpn {\n chain output {\n type filter hook output priority filter; policy drop;\n", {}).level == Level::attention);
    check("firewall: rules that accept everything do not count", check_firewall("table inet nexora {\n chain input {\n type filter hook input priority filter; policy accept;\n", {}).level == Level::attention);
    check("firewall: unreadable is not fine", check_firewall("", {}).level == Level::unknown);
}

void updates()
{
    // 2026-12-23 10:54 in Paris.
    const long long day = 86400, then = 1798019640;
    const std::string log = "[2026-01-01T10:00:00+0100] [PACMAN] Running 'pacman -Syu'\n[2026-12-23T10:54:00+0100] [PACMAN] starting full system upgrade\n";
    check("updates: today", check_updates(log, then + 60, true).level == Level::good && has(check_updates(log, then + 60, true).text, "aujourd'hui"));
    check("updates: 40 days", check_updates(log, then + 40 * day, true).level == Level::attention);
    check("updates: 100 days", check_updates(log, then + 100 * day, true).level == Level::critical);
    check("updates: restart needed", check_updates(log, then, false).level == Level::attention);
    check("updates: new system", has(check_updates("[2026-12-23T10:54:00+0100] [ALPM] installed\n", then + 2 * day, true).text, "installé il y a 2 jours"));
    check("updates: no log", check_updates("", then, true).level == Level::unknown);
    check("updates: broken log", check_updates("[garbage] starting full system upgrade\n", then, true).level == Level::unknown);
}

void packages()
{
    const std::string safe = "PackageRequired\nPackageTrustedOnly\nDatabaseOptional\nDatabaseTrustedOnly\n";
    check("packages: signed", check_packages(safe, {{"core", ""}, {"extra", ""}, {"nexora", ""}}, 0).level == Level::good);
    check("packages: no signature asked", check_packages("PackageNever\n", {{"core", ""}}, 0).level == Level::critical);
    check("packages: one weak repository", check_packages(safe, {{"core", ""}, {"mine", "PackageOptional\n"}}, 0).level == Level::critical);
    check("packages: other sources are named", has(check_packages(safe, {{"core", ""}, {"mine", ""}}, 2).text, "mine") && check_packages(safe, {{"core", ""}}, 2).level == Level::info);
    check("packages: unreadable", check_packages("", {}, 0).level == Level::unknown);
}

void accounts()
{
    const std::string passwd = "root:x:0:0::/root:/bin/bash\nsam:x:1000:1000::/home/sam:/bin/bash\n", shadow = "root:!:1::::::\nsam:$y$abc:1::::::\nbin:!*:1::::::\n";
    check("accounts: fine", check_accounts(passwd, shadow, "# %wheel ALL=(ALL) NOPASSWD: ALL\n%wheel ALL=(ALL) ALL\n").level == Level::good);
    const auto empty = check_accounts(passwd, "root:!:1::::::\nsam::1::::::\n", "");
    check("accounts: no password, and no name shown", empty.level == Level::critical && !has(empty.text, "sam"));
    check("accounts: second root", check_accounts(passwd + "evil:x:0:0::/:/bin/sh\n", shadow, "").level == Level::critical);
    check("accounts: sudo without password", check_accounts(passwd, shadow, "sam ALL=(ALL) NOPASSWD: ALL\n").level == Level::attention);
    check("accounts: unreadable", check_accounts(passwd, "", "").level == Level::unknown);
}

void others()
{
    check("disk: encrypted", check_disk({{"/", "crypt\npart\ndisk\n"}}, true).level == Level::good);
    check("disk: clear on a laptop", check_disk({{"/", "part\ndisk\n"}}, true).level == Level::attention);
    check("disk: clear on a desktop", check_disk({{"/", "part\ndisk\n"}}, false).level == Level::info);
    check("disk: clear home beside an encrypted system", has(check_disk({{"/", "crypt\npart\n"}, {"/home", "part\n"}}, true).text, "/home"));
    check("disk: not found", check_disk({{"/", ""}}, true).level == Level::unknown && check_disk({}, true).level == Level::unknown);
    check("apparmor: off", check_apparmor("N\n", "", 0).action == "apparmor-on" && check_apparmor("", "", 0).level == Level::info);
    check("apparmor: on", check_apparmor("Y\n", "a (enforce)\nb (complain)\nc (unconfined)\n", 3).level == Level::good && has(check_apparmor("Y\n", "a (enforce)\n", 3).text, ": 3."));
    check("apparmor: on but useless", check_apparmor("Y\n", "b (complain)\n", 0).level == Level::attention);
    check("apparmor: unreadable profiles", check_apparmor("Y\n", "", 0).level == Level::unknown);
    check("services", check_services("").level == Level::good && has(check_services("cups.service loaded failed failed CUPS\n").text, "status cups.service"));
    std::string journal;
    for (int i = 0; i < 12; i++) journal += "1000000.5 sudo[1]: pam_unix(sudo:auth): authentication failure; logname= uid=1000 user=motdepasse\n";
    check("logins: many since yesterday", check_logins(journal, 1000100).level == Level::attention && has(check_logins(journal, 1000100).text, "sudo : 12"));
    check("logins: many, but old", check_logins(journal, 1000000 + 3 * 86400).level == Level::info);
    check("logins: names are never shown", !has(check_logins(journal, 1000100).text, "motdepasse"));
    check("logins: none", check_logins("", 1).level == Level::good);
    check("secure boot", check_boot(true, std::string("\6\0\0\0\1", 5)).level == Level::good && check_boot(true, std::string("\6\0\0\0\0", 5)).level == Level::info
        && check_boot(true, "").level == Level::unknown && check_boot(false, "").level == Level::info);
    const auto files = parse_integrity(
        "warning: bash: /usr/bin/bash (SHA256 checksum mismatch)\nwarning: bash: /usr/bin/bash (Modification time mismatch)\nwarning: less: /usr/bin/a (b) c (Size mismatch)\n"
        "warning: sudo: /usr/bin/sudo (Permissions mismatch)\nwarning: x: /usr/lib/x (No such file or directory)\nbackup file: pacman: /etc/pacman.conf (Size mismatch)\nwarning: y: /usr/lib/y (Modification time mismatch)\n");
    check("integrity", files.changed == std::vector<std::string> {"/usr/bin/a (b) c", "/usr/bin/bash"} && files.rights == std::vector<std::string> {"/usr/bin/sudo"} && files.missing == std::vector<std::string> {"/usr/lib/x"});
}

void expected_changes()
{
    const auto files = parse_integrity("warning: libvlc: /usr/lib/vlc/plugins/plugins.dat (Size mismatch)\nwarning: systemd: /var/log/journal (Permissions mismatch)\n");
    check("integrity: what every system changes is left out", files.rights.empty() && files.changed.empty());
    check("integrity: but not another change of the same file", parse_integrity("warning: systemd: /var/log/journal (UID mismatch)\n").rights.size() == 1);
}

void summary()
{
    const Check good {"a", "A", Level::good, "x", ""}, info {"b", "B", Level::info, "y\tz\nw", "go"}, unknown {"c", "C", Level::unknown, "", ""}, bad {"d", "D", Level::critical, "", ""};
    check("summary: the worst one wins", worst({good, info}) == Level::good && worst({good, unknown}) == Level::unknown && worst({bad, unknown}) == Level::critical);
    check("summary: nothing checked is not fine", worst({}) == Level::unknown);
    check("summary: never promises safety", !has(headline(Level::good), "sécuri") && !has(headline(Level::good), "sûr"));
    const auto back = from_machine(to_machine({good, info, bad}));
    check("summary: the window reads what the tool writes", back.size() == 3 && back[1].text == "y z w" && back[1].action == "go" && back[1].level == Level::info && back[2].level == Level::critical);
    check("summary: broken lines are left out", from_machine("a\tb\nx\tstrange\tT\tt\t\n").size() == 1 && from_machine("x\tstrange\tT\tt\t\n")[0].level == Level::unknown);
}

// A folder that looks like the kernel's list of USB devices.
struct FakeUsb {
    fs::path root = fs::temp_directory_path() / ("nexora-usb-" + std::to_string(getpid()));
    UsbGuard guard {{root / "devices", root / "probe", root / "etc"}};

    FakeUsb() { fs::remove_all(root); fs::create_directories(root / "devices"); }
    ~FakeUsb() { fs::remove_all(root); }
    void put(const std::string &name, const std::vector<std::pair<const char *, std::string>> &files)
    {
        fs::create_directories(root / "devices" / name);
        for (const auto &[file, text] : files) std::ofstream(root / "devices" / name / file) << text << "\n";
    }
    void stick(const std::string &port, const std::string &serial, const std::string &product = "Ultra")
    {
        put(port, {{"idVendor", "0781"}, {"idProduct", "5581"}, {"serial", serial}, {"product", product}});
        put(port + ":1.0", {{"bInterfaceClass", "08"}, {"authorized", "1"}});
    }
    std::string state(const std::string &interface)
    {
        std::string text;
        std::ifstream(root / "devices" / interface / "authorized") >> text;
        return text;
    }
};

void usb()
{
    FakeUsb pc;
    pc.put("usb1", {{"idVendor", "1d6b"}});
    pc.stick("1-1", "OLD");
    pc.stick("1-2", "NEW");
    check("usb: nothing is blocked while it is off", pc.guard.plugged("1-2:1.0").empty() && pc.state("1-2:1.0") == "1");
    fs::remove_all(pc.root / "devices" / "1-2"), fs::remove_all(pc.root / "devices" / "1-2:1.0");
    const auto added = pc.guard.turn_on();
    check("usb: what is plugged in stays allowed", added.size() == 1 && added[0].key == "0781:5581:OLD" && pc.guard.plugged("1-1:1.0").empty() && pc.state("1-1:1.0") == "1");

    pc.stick("1-2", "NEW", "Ultra <b>\n\tusb-failed: \"x");
    check("usb: an unknown stick is blocked", pc.guard.plugged("1-2:1.0") == "Ultra b usb-failed x" && pc.state("1-2:1.0") == "0");
    check("usb: blocked only once", pc.guard.plugged("1-2:1.0").empty());
    // A keyboard with a hidden stick: the keys work, the stick does not.
    pc.put("1-3", {{"idVendor", "1234"}, {"idProduct", "0001"}});
    pc.put("1-3:1.0", {{"bInterfaceClass", "03"}, {"authorized", "1"}});
    pc.put("1-3:1.1", {{"bInterfaceClass", "08"}, {"authorized", "1"}});
    check("usb: a keyboard is never blocked", pc.guard.plugged("1-3:1.0").empty() && pc.state("1-3:1.0") == "1");
    check("usb: but the stick hidden in it is", !pc.guard.plugged("1-3:1.1").empty() && pc.state("1-3:1.1") == "0" && pc.state("1-3:1.0") == "1");
    check("usb: strange names are refused", pc.guard.plugged("../1-1:1.0").empty() && pc.guard.plugged("1-2").empty());

    pc.guard.allow("0781:5581:NEW");
    check("usb: allowed", pc.state("1-2:1.0") == "1" && pc.guard.plugged("1-2:1.0").empty());
    bool refused = false;
    try { pc.guard.allow("0781:5581:NOBODY"); } catch (const nexora::Error &) { refused = true; }
    check("usb: only a stick that is there can be allowed", refused);
    pc.guard.forget("0781:5581:NEW");
    check("usb: forgotten, so blocked again", pc.state("1-2:1.0") == "0");

    bool on = false;
    const auto sticks = sticks_from_machine(sticks_to_machine(pc.guard.enabled(), pc.guard.sticks()), on);
    check("usb: the window reads what the tool writes", on && sticks.size() == 3 && std::count_if(sticks.begin(), sticks.end(), [](const Stick &stick) { return stick.blocked; }) == 2);
    pc.guard.turn_off();
    check("usb: off gives everything back", pc.state("1-2:1.0") == "1" && pc.state("1-3:1.1") == "1" && !pc.guard.enabled());
}

void live()
{
    Watcher watcher;
    const auto see = [&](const std::string &line) { const auto alert = watcher.see(line); return alert ? alert->title + "|" + alert->text : std::string(); };
    check("alerts: a blocked stick", has(see("1000.5 pc nexora-usb[9]: usb-blocked: SanDisk Ultra"), "SanDisk Ultra"));
    check("alerts: the firewall", has(see("1000.5 pc nexora-firewall[9]: firewall-off"), "Pare-feu éteint"));
    check("alerts: a VPN that stops alone", has(see("1100.5 pc nexora-vpn[9]: vpn-down: maison"), "« maison » n'est plus connecté"));
    check("alerts: a VPN stopped on purpose", see("1200.5 pc nexora-vpn[9]: vpn-asked").empty() && see("1203.5 pc nexora-vpn[9]: vpn-down: maison").empty()
        && !see("1300.5 pc nexora-vpn[9]: vpn-down: maison").empty());
    const std::string me = std::to_string(getuid());
    const std::string attack = "nexora-shield[9]: shield-alert: id=3 user=" + me + " kind=ransom state=paused files=9 kept=0 program=/home/a/fa%20ct%C3%A9.py about=";
    check("alerts: the shield stopped a program", has(see("1500.5 pc " + attack), "« fa cté.py » a rendu 9 documents illisibles") && has(see("1501.5 pc " + attack), "Il est en pause"));
    check("alerts: a name made to deceive", has(see("1501.5 pc nexora-shield[9]: shield-alert: id=4 user=0 kind=startup state=told files=0 kept=0 program=/x/a%1B[2J%E2%80%AEfdp.exe about=/y/z%FF.desktop"), "« a [2J fdp.exe » a modifié « z\xEF\xBF\xBD.desktop »"));
    check("alerts: what the shield says about another account", see("1502.5 pc nexora-shield[9]: shield-alert: id=3 user=54321 kind=ransom state=paused files=9 kept=0 program=/x about=").empty()
        && see("1503.5 pc other[9]: shield-alert: id=3 user=" + me + " kind=ransom state=paused files=9 kept=0 program=/x about=").empty() && see("1504.5 pc nexora-shield[9]: shield-alert: id=3 user=" + me + " kind=x").empty());
    check("alerts: another program cannot speak for the VPN", see("1400.5 pc other[9]: vpn-down: maison").empty());
    const std::string wrong = " pc sudo[9]: pam_unix(sudo:auth): authentication failure; logname= uid=1000 user=motdepasse";
    check("alerts: one mistake is not an alert", see("1000.0" + wrong).empty() && see("1001.0" + wrong).empty());
    const auto many = see("1002.0 pc sudo[9]: pam_unix(sudo:auth): 3 more authentication failures; user=motdepasse");
    check("alerts: five refusals are one", has(many, "5 essais") && see("1003.0" + wrong).empty());
    check("alerts: names are never shown", !has(many, "motdepasse"));
    Watcher slow;
    bool quiet = true;
    for (int i = 0; i < 9; i++) quiet = quiet && !slow.see(std::to_string(1000 + i * 400) + ".0" + wrong);
    check("alerts: mistakes spread over an hour stay quiet", quiet);
    check("alerts: locked account", has(see("1010.0 pc sudo[9]: pam_faillock(sudo:auth): Consecutive login failures for user motdepasse account temporarily locked"), "Compte bloqué"));
    const std::string denied = " pc kernel: audit: type=1400 audit(1.2:3): apparmor=\"DENIED\" operation=\"open\" class=\"file\" profile=\"ping\" name=\"/etc/shadow\" pid=1 comm=\"ping\"";
    check("alerts: AppArmor, once per program", has(see("2000.0" + denied), "ping") && see("2001.0" + denied).empty() && !see("9000.0" + denied).empty());
    check("alerts: a new account", has(see("3000.0 pc useradd[9]: new user: name=intrus, UID=1001, GID=1001, home=/home/intrus"), "intrus"));
    check("alerts: a new administrator", has(see("3000.0 pc usermod[9]: add 'intrus' to group 'wheel'"), "intrus") && see("3000.0 pc usermod[9]: add 'intrus' to shadow group 'wheel'").empty()
        && has(see("3000.0 pc gpasswd[9]: user intrus added by root to group wheel"), "intrus"));
    check("alerts: the rest is ignored", see("").empty() && see("x").empty() && see("1 pc").empty() && see("1000.0 pc sudo[9]: session opened").empty());
    check("alerts: the history", has(alerts_to_text({}), "Aucune alerte") && has(alerts_to_text({{"usb", Level::critical, "A", "B", 1000}}), "[Critique] A : B"));
}

}

int main()
{
    usb();
    live();
    firewall();
    updates();
    packages();
    accounts();
    others();
    expected_changes();
    summary();
    return failed ? 1 : 0;
}
