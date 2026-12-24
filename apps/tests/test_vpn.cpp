#include "common/text.hpp"
#include "vpn/killswitch.hpp"
#include "vpn/manager.hpp"
#include "vpn/profile.hpp"
#include "vpn/store.hpp"

#include <functional>
#include <iostream>

using namespace nexora;
using namespace nexora::vpn;

namespace {

int failed = 0;

void check(const char *name, bool good)
{
    std::cout << (good ? "ok   " : "FAIL ") << name << '\n';
    failed += !good;
}

bool refuses(const std::function<void()> &action, const std::string &secret = {})
{
    try {
        action();
    } catch (const Error &error) {
        return secret.empty() || std::string(error.what()).find(secret) == std::string::npos;
    }
    return false;
}

const std::string key = "yAnz5TF+lXXJte14tji3zlMNq+hd2rYUIgJBgB3fBmk=";
const std::string good = "[Interface]\r\nPrivateKey = " + key + "\r\nAddress = 10.2.0.2/32, fd00::2/128\r\nDNS = 10.2.0.1, example.org\r\nPostUp = rm -rf /\r\n"
    "\r\n[Peer] # serveur\r\nPublicKey = " + key + "\r\nPresharedKey = " + key + "\r\nEndpoint = [2001:db8::1]:51820\r\nAllowedIPs = 0.0.0.0/0, ::/0\r\n";

std::string without(const std::string &line)
{
    std::string text = good;
    const auto at = text.find(line);
    return text.erase(at, text.find('\n', at) - at + 1);
}

}

int main()
{
    const WireGuard profile = parse_wireguard(good);
    check("wireguard: addresses", profile.addresses.size() == 2 && profile.dns.size() == 1 && profile.search.size() == 1);
    check("wireguard: IPv6 server", profile.peers.size() == 1 && profile.peers[0].host == "2001:db8::1" && profile.peers[0].port == 51820);
    check("wireguard: commands are left out", profile.ignored.size() == 1 && wireguard_keyfile(profile, "a", "b", "nxv0").find("rm -rf") == std::string::npos);
    check("wireguard: covers IPv4 and IPv6", coverage(profile).ipv4 && coverage(profile).ipv6);
    const std::string file = wireguard_keyfile(profile, "Mon [VPN]\n", "b", "nxv0");
    check("wireguard: own DNS only", file.find("dns-priority=-50") != std::string::npos && file.find("autoconnect=false") != std::string::npos);
    check("wireguard: a name cannot add settings", file.find("id=Mon [VPN]\\n") != std::string::npos);
    for (const char *line : {"PrivateKey", "Address", "PublicKey", "Endpoint", "AllowedIPs"}) check((std::string("wireguard: needs ") + line).c_str(), refuses([&] { parse_wireguard(without(line)); }));
    check("wireguard: bad key, kept out of the message", refuses([] { parse_wireguard("[Interface]\nPrivateKey = SECRETSECRET\n"); }, "SECRET"));
    for (const char *text : {"", "hello", "[Interface", "[Interface]\nx", "[Peer]\nEndpoint = a:0", "[Peer]\nEndpoint = a b:1", "[Interface]\nAddress = 1.2.3.4/33", "[Interface]\nMTU = 9x", "PrivateKey = a"})
        check("wireguard: refuses a broken file", refuses([&] { parse_wireguard(text); }));

    const std::string ovpn = "client\ndev tun\nproto udp\nremote vpn.example.org 1194\nremote 192.0.2.1 443 tcp-client\nauth-user-pass /etc/shadow\nup /tmp/x.sh\nscript-security 2\nplugin a.so\n"
        "<ca>\n-----BEGIN CERTIFICATE-----\nup x\n-----END CERTIFICATE-----\n</ca>\n";
    const OpenVpn open = parse_openvpn(ovpn, "/nowhere");
    check("openvpn: servers", open.servers.size() == 2 && open.servers[0].protocol == "udp" && open.servers[1].port == 443 && open.servers[1].protocol == "tcp");
    check("openvpn: commands are left out", open.text.find("x.sh") == std::string::npos && open.text.find("plugin") == std::string::npos && open.text.find("script-security") == std::string::npos);
    check("openvpn: password file left out", open.asks_password && open.text.find("shadow") == std::string::npos);
    check("openvpn: certificates kept", open.text.find("\nup x\n") != std::string::npos);
    for (const char *text : {"", "client\n", "client\nremote a\n", "remote a\n<ca>\nx\n</ca>\n", "client\nremote a\n<ca>\nx\n", "client\nconfig b.ovpn\nremote a\n<ca>\nx\n</ca>\n", "client\nremote a 99999\n<ca>\nx\n</ca>\n",
             "client\nremote a\nca /etc/hostname\n", "client\nremote a\n<up>\nx\n</up>\n", "client\nremote a;b\n<ca>\nx\n</ca>\n"})
        check("openvpn: refuses a broken file", refuses([&] { parse_openvpn(text, "/nowhere"); }));

    Entry entry {"0d2f6a3e-6f7b-4b0f-8f0e-1c2d3e4f5a6b", "Été = 1", "wireguard", "nxv3", true, true, false, true, {{"vpn.example.org", 51820, "udp", "192.0.2.7"}, {"2001:db8::1", 443, "tcp", ""}}};
    const Entry copy = deserialize(serialize(entry));
    check("store: nothing is lost", serialize(copy) == serialize(entry) && copy.name == entry.name && copy.servers[0].target() == "192.0.2.7" && copy.servers[1].text() == "[2001:db8::1]:443");
    check("store: refuses a broken card", refuses([] { deserialize("uuid=x\nname=a\n"); }));
    check("store: names", clean_name("../a\nb") == "a b" && clean_name("--") == "VPN" && clean_name(std::string(200, 'a')).size() == 60);

    const std::string rules = lock_rules(entry.servers, false), open_rules = lock_rules(entry.servers, true);
    check("lock: closed by default", rules.find("hook output priority filter; policy drop;") != std::string::npos && rules.find("192.168.0.0") == std::string::npos);
    check("lock: servers by address", rules.find("ip daddr 192.0.2.7 udp dport 51820 accept") != std::string::npos && rules.find("ip6 daddr 2001:db8::1 tcp dport 443 accept") != std::string::npos && rules.find("example") == std::string::npos);
    check("lock: no local DNS", open_rules.find("dport { 53, 853 } reject") < open_rules.find("192.168.0.0"));
    check("lock: a name opens nothing", lock_rules({{"vpn.example.org", 1, "udp", ""}}, false).find("dport 1 ") == std::string::npos);
    check("speed: the average of ping", read_ping("3 packets transmitted, 3 received\nrtt min/avg/max/mdev = 11.241/12.503/14.007/0.921 ms\n") == 12.503);
    check("speed: no answer", read_ping("3 packets transmitted, 0 received, 100% packet loss, time 408ms\n") == -1 && read_ping("") == -1 && read_ping("rtt min/avg/max/mdev = x") == -1);
    check("duration: easy to read", duration(20) == "moins d'une minute" && duration(300) == "5 min" && duration(3900) == "1 h 5 min" && duration(90000) == "1 jour 1 h");
    std::cout << failed << " failed\n";
    return failed != 0;
}
