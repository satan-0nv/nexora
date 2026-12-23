#include "vpn/profile.hpp"

#include "common/text.hpp"

#include <glib.h>
#include <set>
#include <sys/socket.h>

namespace nexora::vpn {

namespace {

// A key is 32 bytes, written as 44 base64 characters. The decoded copy is wiped
// before it is freed; "volatile" keeps the compiler from skipping that.
bool key(const std::string &text)
{
    if (text.size() != 44 || text.back() != '=') return false;
    for (std::size_t i = 0; i < 43; i++)
        if (!g_ascii_isalnum(text[i]) && text[i] != '+' && text[i] != '/') return false;
    gsize size = 0;
    guchar *data = g_base64_decode(text.c_str(), &size);
    if (data) {
        volatile guchar *wipe = data;
        for (gsize i = 0; i < size; i++) wipe[i] = 0;
    }
    g_free(data);
    return size == 32;
}

void endpoint(const std::string &text, WireGuardPeer &peer)
{
    const auto colon = text.rfind(':');
    long port = 0;
    if (colon == std::string::npos || !number(std::string_view(text).substr(colon + 1), 1, 65535, port))
        throw Error("Adresse du serveur invalide : il faut « serveur:port ».");
    std::string host = text.substr(0, colon);
    int family = 0;
    if (host.size() > 2 && host.front() == '[' && host.back() == ']') {
        host = host.substr(1, host.size() - 2);
        if (!address(host, family) || family != AF_INET6) throw Error("Adresse IPv6 du serveur invalide.");
    } else if (!address(host, family) && !hostname(host)) {
        throw Error("Nom du serveur invalide.");
    }
    peer.host = host;
    peer.port = static_cast<int>(port);
}

void list(GKeyFile *file, const char *group, const char *name, const std::vector<std::string> &values)
{
    std::string text;
    for (const auto &value : values) text += value + ";";
    if (!text.empty()) g_key_file_set_value(file, group, name, text.c_str());
}

}

std::string Server::text() const
{
    const bool six = host.find(':') != std::string::npos;
    return (six ? "[" + host + "]" : host) + ":" + std::to_string(port);
}

WireGuard parse_wireguard(const std::string &text)
{
    // wg-quick would run these four as root. We never do.
    static const std::set<std::string> commands = {"preup", "postup", "predown", "postdown"};
    static const std::set<std::string> unused = {"table", "saveconfig", "fwmark"};
    WireGuard result;
    enum { none, interface, peer } section = none;
    int line_number = 0;
    for (std::string line : lines(text)) {
        line_number++;
        line = trim(line.substr(0, line.find('#')));
        if (line.empty()) continue;
        const std::string where = " (ligne " + std::to_string(line_number) + ").";
        if (line.front() == '[') {
            const std::string title = lower(line);
            if (title == "[interface]") section = interface;
            else if (title == "[peer]") {
                section = peer;
                result.peers.emplace_back();
            } else throw Error("Partie inconnue dans le fichier WireGuard" + where);
            continue;
        }
        const auto at = line.find('=');
        if (at == std::string::npos || section == none) throw Error("Ce fichier n'est pas une configuration WireGuard" + where);
        const std::string name = lower(trim(line.substr(0, at))), value = trim(line.substr(at + 1));
        long whole = 0;
        int family = 0;
        if (section == interface) {
            if (name == "privatekey") {
                if (!key(value)) throw Error("Clé privée invalide" + where);
                result.private_key = value;
            } else if (name == "address") {
                for (const auto &item : split(value, ',')) {
                    if (!network(item, family)) throw Error("Adresse invalide" + where);
                    result.addresses.push_back(item.find('/') != std::string::npos ? item : item + (family == AF_INET ? "/32" : "/128"));
                }
            } else if (name == "dns") {
                for (const auto &item : split(value, ',')) {
                    if (address(item, family)) result.dns.push_back(item);
                    else if (hostname(item)) result.search.push_back(item);
                    else throw Error("DNS invalide" + where);
                }
            } else if (name == "mtu") {
                if (!number(value, 576, 65535, whole)) throw Error("MTU invalide" + where);
                result.mtu = static_cast<int>(whole);
            } else if (name == "listenport") {
                if (!number(value, 0, 65535, whole)) throw Error("Port invalide" + where);
                result.listen_port = static_cast<int>(whole);
            } else if (commands.count(name) || unused.count(name)) {
                result.ignored.push_back(trim(line.substr(0, at)));
            } else throw Error("Réglage inconnu dans [Interface]" + where);
        } else {
            auto &current = result.peers.back();
            if (name == "publickey") {
                if (!key(value)) throw Error("Clé publique invalide" + where);
                current.public_key = value;
            } else if (name == "presharedkey") {
                if (!key(value)) throw Error("Clé partagée invalide" + where);
                current.preshared_key = value;
            } else if (name == "endpoint") {
                endpoint(value, current);
            } else if (name == "allowedips") {
                for (const auto &item : split(value, ',')) {
                    if (!network(item, family)) throw Error("AllowedIPs invalide" + where);
                    current.allowed.push_back(item);
                }
            } else if (name == "persistentkeepalive") {
                if (lower(value) == "off") whole = 0;
                else if (!number(value, 0, 65535, whole)) throw Error("PersistentKeepalive invalide" + where);
                // Without a regular sign of life, a home router forgets the connection after a
                // while, and we could not tell a quiet server from a dead one.
                current.keepalive = whole ? static_cast<int>(whole) : 25;
            } else throw Error("Réglage inconnu dans [Peer]" + where);
        }
    }
    if (result.private_key.empty()) throw Error("Il manque la clé privée (PrivateKey).");
    if (result.addresses.empty()) throw Error("Il manque l'adresse (Address).");
    if (result.peers.empty()) throw Error("Il manque le serveur ([Peer]).");
    for (const auto &item : result.peers) {
        if (item.public_key.empty()) throw Error("Il manque la clé publique du serveur (PublicKey).");
        if (item.host.empty()) throw Error("Il manque l'adresse du serveur (Endpoint).");
        if (item.allowed.empty()) throw Error("Il manque les adresses à protéger (AllowedIPs).");
    }
    return result;
}

// Some files write "everything" as two halves, to win over the normal route.
Coverage coverage(const WireGuard &profile)
{
    Coverage result;
    bool low4 = false, high4 = false, low6 = false, high6 = false;
    for (const auto &item : profile.peers) {
        for (const auto &range : item.allowed) {
            if (range == "0.0.0.0/0") result.ipv4 = true;
            if (range == "::/0") result.ipv6 = true;
            low4 |= range == "0.0.0.0/1";
            high4 |= range == "128.0.0.0/1";
            low6 |= range == "::/1";
            high6 |= range == "8000::/1";
        }
    }
    result.ipv4 |= low4 && high4;
    result.ipv6 |= low6 && high6;
    return result;
}

std::string wireguard_keyfile(const WireGuard &profile, const std::string &name, const std::string &uuid, const std::string &device)
{
    GKeyFile *file = g_key_file_new();
    g_key_file_set_string(file, "connection", "id", name.c_str());
    g_key_file_set_string(file, "connection", "uuid", uuid.c_str());
    g_key_file_set_string(file, "connection", "type", "wireguard");
    g_key_file_set_string(file, "connection", "interface-name", device.c_str());
    g_key_file_set_string(file, "connection", "autoconnect", "false");
    g_key_file_set_string(file, "connection", "autoconnect-retries", "0");
    g_key_file_set_string(file, "wireguard", "private-key", profile.private_key.c_str());
    if (profile.mtu) g_key_file_set_integer(file, "wireguard", "mtu", profile.mtu);
    if (profile.listen_port) g_key_file_set_integer(file, "wireguard", "listen-port", profile.listen_port);
    for (const auto &peer : profile.peers) {
        const std::string group = "wireguard-peer." + peer.public_key;
        const bool six = peer.host.find(':') != std::string::npos;
        g_key_file_set_value(file, group.c_str(), "endpoint", ((six ? "[" + peer.host + "]" : peer.host) + ":" + std::to_string(peer.port)).c_str());
        g_key_file_set_integer(file, group.c_str(), "persistent-keepalive", peer.keepalive);
        if (!peer.preshared_key.empty()) {
            g_key_file_set_value(file, group.c_str(), "preshared-key", peer.preshared_key.c_str());
            g_key_file_set_integer(file, group.c_str(), "preshared-key-flags", 0);
        }
        list(file, group.c_str(), "allowed-ips", peer.allowed);
    }
    for (const int wanted : {AF_INET, AF_INET6}) {
        const char *group = wanted == AF_INET ? "ipv4" : "ipv6";
        int count = 0, family = 0;
        for (const auto &item : profile.addresses)
            if (network(item, family) && family == wanted)
                g_key_file_set_value(file, group, ("address" + std::to_string(++count)).c_str(), item.c_str());
        g_key_file_set_string(file, group, "method", count ? "manual" : "disabled");
        if (!count) continue;
        std::vector<std::string> dns;
        for (const auto &item : profile.dns)
            if (address(item, family) && family == wanted) dns.push_back(item);
        list(file, group, "dns", dns);
        list(file, group, "dns-search", profile.search);
        // A negative number means "only this DNS": the one of the router is left out.
        g_key_file_set_integer(file, group, "dns-priority", -50);
    }
    char *text = g_key_file_to_data(file, nullptr, nullptr);
    std::string result = text;
    g_free(text);
    g_key_file_free(file);
    return result;
}

}
