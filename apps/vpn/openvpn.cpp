#include "vpn/profile.hpp"

#include "common/text.hpp"
#include "vpn/store.hpp"

#include <map>
#include <set>

namespace nexora::vpn {

OpenVpn parse_openvpn(const std::string &text, const std::string &folder)
{
    // These lines run programs as root, write files or change the user. A file found
    // on a website has no reason to do that, so we drop them and say so.
    static const std::set<std::string> refused = {
        "up", "down", "up-restart", "up-delay", "down-pre", "route-up", "route-pre-down", "ipchange", "tls-verify", "auth-user-pass-verify",
        "client-connect", "client-disconnect", "client-crresponse", "learn-address", "plugin", "script-security", "daemon", "log",
        "log-append", "status", "status-version", "writepid", "chroot", "cd", "user", "group", "iproute", "tls-export-cert", "engine",
        "providers", "pkcs11-providers", "pkcs11-id", "askpass", "dns-updown", "setenv", "setenv-safe", "dev-node", "windows-driver",
        "block-outside-dns", "register-dns", "machine-readable-output", "syslog", "inetd", "suppress-timestamps", "tmp-dir"};
    static const std::set<std::string> files = {"ca", "cert", "key", "tls-auth", "tls-crypt", "tls-crypt-v2", "extra-certs", "secret"};

    OpenVpn result;
    std::vector<Server> servers;
    std::set<std::string> ignored;
    std::string block, output, protocol = "udp";
    long port = 1194;
    bool client = false, authority = false;
    int line_number = 0;

    for (const std::string &raw : lines(text)) {
        line_number++;
        const std::string line = trim(raw), where = " (ligne " + std::to_string(line_number) + ").";
        // Inside <ca>...</ca>: copy as is, this is a certificate and not settings.
        if (!block.empty()) {
            if (line == "</" + block + ">") block.clear();
            output += line + "\n";
            continue;
        }
        if (line.empty() || line.front() == '#' || line.front() == ';') continue;
        if (line.front() == '<') {
            if (line.size() < 3 || line.back() != '>' || line[1] == '/') throw Error("Bloc invalide dans le fichier OpenVPN" + where);
            block = line.substr(1, line.size() - 2);
            if (!files.count(block) && block != "pkcs12") throw Error("Bloc « " + block + " » non pris en charge" + where);
            authority |= block == "ca" || block == "pkcs12";
            output += line + "\n";
            continue;
        }
        auto parts = words(line);
        std::string name = lower(parts.front());
        if (name.rfind("--", 0) == 0) name = name.substr(2);
        for (const char c : name)
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
                throw Error("Ce fichier n'est pas une configuration OpenVPN" + where);
        // It would pull in another file that we have not checked.
        if (name == "config") throw Error("Ce fichier en appelle un autre (« config ») : ce n'est pas accepté" + where);
        if (refused.count(name) || name.rfind("management", 0) == 0) {
            ignored.insert(name);
            continue;
        }
        if (name == "client" || name == "tls-client") client = true;
        if (name == "proto" && parts.size() > 1) protocol = lower(parts[1]);
        if (name == "port" && (parts.size() < 2 || !number(parts[1], 1, 65535, port))) throw Error("Port invalide" + where);
        if (name == "remote") {
            Server server;
            int family = 0;
            if (parts.size() < 2 || (!address(parts[1], family) && !hostname(parts[1]))) throw Error("Serveur invalide" + where);
            server.host = parts[1];
            long value = 0;
            if (parts.size() > 2) {
                if (!number(parts[2], 1, 65535, value)) throw Error("Port invalide" + where);
                server.port = static_cast<int>(value);
            }
            server.protocol = parts.size() > 3 ? lower(parts[3]) : "";
            servers.push_back(server);
        }
        if (name == "auth-user-pass") {
            result.asks_password = true;
            // Some files point to a password in plain text next to them. We ask instead.
            if (parts.size() > 1) ignored.insert("auth-user-pass (fichier)");
            output += "auth-user-pass\n";
            continue;
        }
        if (name == "pkcs12") throw Error("Les fichiers pkcs12 séparés ne sont pas pris en charge : demande un fichier .ovpn complet" + where);
        if (files.count(name) && parts.size() > 1 && parts[1] != "[inline]") {
            const std::string path = parts[1].front() == '/' ? parts[1] : folder + "/" + parts[1];
            const std::string content = read_file(path, 256 * 1024);
            // We run as root: "ca /etc/shadow" must not copy that file into the profile.
            if (content.find("-----BEGIN ") == std::string::npos) throw Error("Le fichier « " + parts[1] + " » n'est pas un certificat ou une clé" + where);
            // A closing tag hidden in the file would let it add its own settings after it.
            if (content.find("\n</") != std::string::npos) throw Error("Le fichier « " + parts[1] + " » n'est pas valide" + where);
            output += "<" + name + ">\n" + content + (content.back() == '\n' ? "" : "\n") + "</" + name + ">\n";
            if (name == "tls-auth" && parts.size() > 2) output += "key-direction " + parts[2] + "\n";
            authority |= name == "ca";
            continue;
        }
        output += line + "\n";
    }
    if (!block.empty()) throw Error("Le bloc <" + block + "> n'est pas fermé.");
    if (servers.empty()) throw Error("Il manque l'adresse du serveur (remote).");
    if (!client) throw Error("Ce fichier n'est pas une configuration de client OpenVPN.");
    if (!authority) throw Error("Il manque le certificat de l'autorité (ca).");
    for (auto &server : servers) {
        // "port" and "proto" can come after "remote" in the file, so we fill the gaps here.
        if (!server.port) server.port = static_cast<int>(port);
        if (server.protocol.empty()) server.protocol = protocol;
        server.protocol = server.protocol.rfind("tcp", 0) == 0 ? "tcp" : "udp";
    }
    result.text = output;
    result.servers = servers;
    result.ignored.assign(ignored.begin(), ignored.end());
    return result;
}

}
