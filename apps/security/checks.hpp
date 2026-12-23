#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace nexora::security {

// "unknown" is a level of its own: what we could not check is never shown as fine.
enum class Level { good, info, unknown, attention, critical };

struct Check {
    std::string id, title;
    Level level = Level::unknown;
    std::string text;
    std::string action;
};

struct Socket {
    std::string protocol, program;
    long port = 0;
    bool exposed = false;
};

struct Integrity {
    std::vector<std::string> changed, rights, missing;
};

std::vector<Socket> parse_sockets(const std::string &text);

Check check_firewall(const std::string &rules, const std::vector<Socket> &sockets);
Check check_updates(const std::string &log, long long now, bool kernel_present);
Check check_packages(const std::string &general, const std::map<std::string, std::string> &repositories, int foreign);
Check check_accounts(const std::string &passwd, const std::string &shadow, const std::string &sudoers);
Check check_disk(const std::vector<std::pair<std::string, std::string>> &mounts, bool laptop);
Check check_apparmor(const std::string &enabled, const std::string &profiles, int denied);
Check check_services(const std::string &failed);
Check check_logins(const std::string &journal, long long now);
Check check_boot(bool uefi, const std::string &variable);
Check check_usb(int devices, bool blocking, int refused);

Integrity parse_integrity(const std::string &text);

Level worst(const std::vector<Check> &checks);
std::string headline(Level level);
std::string to_machine(const std::vector<Check> &checks);
std::vector<Check> from_machine(const std::string &text);
std::string to_text(const std::vector<Check> &checks);

}
