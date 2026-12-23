#pragma once

#include <string>
#include <vector>

namespace nexora::vpn {

struct Server {
    std::string host;
    int port = 0;
    std::string protocol = "udp";
    std::string pinned;

    std::string text() const;
    const std::string &target() const { return pinned.empty() ? host : pinned; }
};

struct WireGuardPeer {
    std::string public_key;
    std::string preshared_key;
    std::string host;
    int port = 0;
    int keepalive = 25;
    std::vector<std::string> allowed;
};

struct WireGuard {
    std::string private_key;
    std::vector<std::string> addresses;
    std::vector<std::string> dns;
    std::vector<std::string> search;
    int mtu = 0;
    int listen_port = 0;
    std::vector<WireGuardPeer> peers;
    std::vector<std::string> ignored;
};

struct OpenVpn {
    std::string text;
    std::vector<Server> servers;
    bool asks_password = false;
    std::vector<std::string> ignored;
};

struct Coverage {
    bool ipv4 = false;
    bool ipv6 = false;
};

WireGuard parse_wireguard(const std::string &text);
std::string wireguard_keyfile(const WireGuard &profile, const std::string &name, const std::string &uuid, const std::string &device);
Coverage coverage(const WireGuard &profile);

OpenVpn parse_openvpn(const std::string &text, const std::string &folder);

}
