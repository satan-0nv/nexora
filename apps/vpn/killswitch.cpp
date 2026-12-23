#include "vpn/killswitch.hpp"

#include "common/process.hpp"
#include "common/text.hpp"
#include "vpn/store.hpp"

#include <filesystem>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

namespace nexora::vpn {

namespace {

const std::string settings = "/etc/nexora/vpn-lock.conf";
const std::string unit = "nexora-vpn-lock.service";

}

// The settings file is the switch: if it is there, the lock is on, even if we
// cannot read what is inside. When in doubt, stay closed.
Lock read_lock()
{
    Lock lock;
    if (access(settings.c_str(), F_OK) != 0) return lock;
    lock.enabled = true;
    try {
        lock.lan = pairs(read_file(settings, 4096))["LAN"] == "1";
    } catch (const Error &) {
        lock.lan = false;
    }
    return lock;
}

// Everything is refused, then we list what may leave: the tunnel, what it takes
// to join a network (DHCP and IPv6 neighbours), and the VPN servers themselves.
std::string lock_rules(const std::vector<Server> &servers, bool lan)
{
    std::string rules =
        // Create, delete, create again: nft applies the whole text in one go, so there
        // is no moment without a lock while the rules change.
        "table inet nexora_vpn {}\n"
        "delete table inet nexora_vpn\n"
        "table inet nexora_vpn {\n"
        "    chain output {\n"
        "        type filter hook output priority filter; policy drop;\n"
        "        oifname \"lo\" accept\n"
        "        oifname \"nxv*\" accept\n"
        "        udp sport 68 udp dport 67 accept\n"
        "        ip6 daddr { fe80::/10, ff02::/16 } udp sport 546 udp dport 547 accept\n"
        "        icmpv6 type { nd-router-solicit, nd-neighbor-solicit, nd-neighbor-advert, mld2-listener-report } accept\n";
    for (const auto &server : servers) {
        int family = 0;
        // Still a name, not an address: we cannot open the lock for it.
        if (!address(server.target(), family)) continue;
        rules += std::string("        ") + (family == AF_INET ? "ip" : "ip6") + " daddr " + server.target() + " " + (server.protocol == "tcp" ? "tcp" : "udp")
            + " dport " + std::to_string(server.port) + " accept\n";
    }
    const std::string local4 = "{ 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16, 169.254.0.0/16, 224.0.0.0/24, 239.255.255.250, 255.255.255.255 }";
    const std::string local6 = "{ fe80::/10, fc00::/7, ff02::/16 }";
    if (lan) {
        // The router is on the local network too. Without this line it would answer
        // our DNS questions and see every site we visit.
        rules += "        meta l4proto { tcp, udp } th dport { 53, 853 } reject with icmpx type admin-prohibited\n"
                 "        ip daddr " + local4 + " accept\n"
                 "        ip6 daddr " + local6 + " accept\n";
    }
    // Refuse out loud: programs fail at once instead of waiting for a minute.
    rules += "        reject with icmpx type admin-prohibited\n"
             "    }\n"
             "    chain forward {\n"
             "        type filter hook forward priority filter; policy drop;\n"
             "        oifname \"nxv*\" accept\n"
             "        iifname \"nxv*\" ct state established,related accept\n";
    if (lan) {
        rules += "        meta l4proto { tcp, udp } th dport { 53, 853 } drop\n"
                 "        ip daddr " + local4 + " accept\n"
                 "        ip6 daddr " + local6 + " accept\n";
    }
    return rules + "    }\n}\n";
}

bool lock_loaded()
{
    return run({"nft", "list", "table", "inet", "nexora_vpn"}).ok();
}

// If a rule is not accepted, we fall back to the strictest lock rather than none.
bool apply_lock(const std::vector<Server> &servers, bool lan)
{
    if (run({"nft", "-f", "-"}, lock_rules(servers, lan)).ok()) return true;
    run({"nft", "-f", "-"}, lock_rules({}, false));
    return false;
}

void enable_lock(const std::vector<Server> &servers, bool lan)
{
    std::filesystem::create_directories("/etc/nexora");
    const bool before = read_lock().enabled;
    write_file(settings, std::string("LAN=") + (lan ? "1" : "0") + "\n", 0644);
    run({"systemctl", "enable", unit});
    // A lock that would be gone after a restart is worse than a clear error.
    const bool registered = run({"systemctl", "is-enabled", unit}).ok();
    if (registered && apply_lock(servers, lan)) return;
    if (!before) disable_lock();
    throw Error(registered ? "Le blocage n'a pas pu être chargé dans le pare-feu." : "Le blocage n'a pas pu être activé pour le prochain démarrage.");
}

void disable_lock()
{
    std::error_code ignored;
    std::filesystem::remove(settings, ignored);
    run({"systemctl", "disable", unit});
    if (lock_loaded() && !run({"nft", "delete", "table", "inet", "nexora_vpn"}).ok()) throw Error("Le blocage n'a pas pu être retiré du pare-feu.");
}

}
