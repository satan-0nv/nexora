#include "vpn/manager.hpp"

#include "common/process.hpp"
#include "common/text.hpp"
#include "vpn/killswitch.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <glib.h>
#include <netdb.h>
#include <set>
#include <sys/stat.h>
#include <syslog.h>
#include <thread>

namespace nexora::vpn {

namespace {

const std::string secrets = "/etc/NetworkManager/nexora-vpn";
const std::string trusted_file = "/var/lib/nexora-vpn/trusted";
const std::string clock_folder = "/run/nexora-vpn";

std::string keyfile(const Entry &entry)
{
    return "/etc/NetworkManager/system-connections/nexora-vpn-" + entry.uuid + ".nmconnection";
}

std::string new_uuid()
{
    char *text = g_uuid_string_random();
    const std::string result = text;
    g_free(text);
    return result;
}

std::string edit(const std::string &text, const std::function<void(GKeyFile *)> &change)
{
    GKeyFile *file = g_key_file_new();
    if (!g_key_file_load_from_data(file, text.c_str(), text.size(), G_KEY_FILE_NONE, nullptr)) {
        g_key_file_free(file);
        throw Error("Le réglage enregistré par NetworkManager est illisible.");
    }
    change(file);
    char *data = g_key_file_to_data(file, nullptr, nullptr);
    const std::string result = data;
    g_free(data);
    g_key_file_free(file);
    return result;
}

// NetworkManager sometimes says "yes" and ignores the file. So we ask for the
// connection right after, and clean up if it is not there.
void load(const Entry &entry, const std::string &text)
{
    write_file(keyfile(entry), text, 0600);
    const auto result = run({"nmcli", "connection", "load", keyfile(entry)});
    if (!result.ok() || result.err.find("Could not load") != std::string::npos
        || !run({"nmcli", "-g", "connection.uuid", "connection", "show", "uuid", entry.uuid}).ok()) {
        std::error_code ignored;
        std::filesystem::remove(keyfile(entry), ignored);
        run({"nmcli", "connection", "reload"});
        throw Error("NetworkManager refuse cette configuration.");
    }
}

// The OpenVPN module picks its own subfolder, and it has changed with versions.
// Looking for the uuid everywhere is the only way to leave no key behind.
void delete_certificates(const std::string &uuid)
{
    std::error_code problem;
    std::vector<std::filesystem::path> found;
    for (std::filesystem::recursive_directory_iterator item(secrets, problem), end; !problem && item != end; item.increment(problem))
        if (item->path().filename().string().rfind(uuid, 0) == 0) found.push_back(item->path());
    for (const auto &path : found) std::filesystem::remove(path, problem);
}

std::string where(const Server &server)
{
    const bool six = server.target().find(':') != std::string::npos;
    return (six ? "[" + server.target() + "]" : server.target()) + ":" + std::to_string(server.port);
}

void write_servers(GKeyFile *file, const Entry &entry)
{
    if (entry.wireguard()) {
        gsize count = 0;
        char **groups = g_key_file_get_groups(file, &count);
        std::size_t next = 0;
        for (gsize i = 0; i < count; i++)
            if (g_str_has_prefix(groups[i], "wireguard-peer.") && next < entry.servers.size())
                g_key_file_set_value(file, groups[i], "endpoint", where(entry.servers[next++]).c_str());
        g_strfreev(groups);
        return;
    }
    std::string text;
    for (const auto &server : entry.servers) text += (text.empty() ? "" : ", ") + where(server) + ":" + server.protocol;
    g_key_file_set_value(file, "vpn", "remote", text.c_str());
}

// IPv4 first: many home connections announce an IPv6 that does not work.
std::string resolve(const std::string &host)
{
    addrinfo hints {}, *found = nullptr;
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_flags = AI_ADDRCONFIG;
    if (getaddrinfo(host.c_str(), nullptr, &hints, &found) != 0 || !found) return {};
    std::string result;
    for (const int family : {AF_INET, AF_INET6}) {
        for (const addrinfo *item = found; item && result.empty(); item = item->ai_next) {
            char text[NI_MAXHOST];
            if (item->ai_family == family && getnameinfo(item->ai_addr, item->ai_addrlen, text, sizeof(text), nullptr, 0, NI_NUMERICHOST) == 0) result = text;
        }
    }
    freeaddrinfo(found);
    return result;
}

// With the lock on, the PC cannot ask a DNS for the address of the VPN server.
// So we look it up now and keep it.
void pin(Entry &entry)
{
    for (auto &server : entry.servers) {
        int family = 0;
        if (!server.pinned.empty() || address(server.host, family)) continue;
        server.pinned = resolve(server.host);
        if (server.pinned.empty())
            throw Error("L'adresse du serveur de « " + entry.name + " » n'a pas pu être trouvée. Vérifie ta connexion Internet, puis recommence.");
    }
}

std::vector<Server> all_servers(const std::vector<Entry> &known)
{
    std::vector<Server> result;
    for (const auto &entry : known) result.insert(result.end(), entry.servers.begin(), entry.servers.end());
    return result;
}

void refresh_lock()
{
    const Lock lock = read_lock();
    if (lock.enabled && !apply_lock(all_servers(entries()), lock.lan)) throw Error("Les règles du blocage n'ont pas pu être mises à jour : tout reste bloqué.");
}

void rewrite(const Entry &entry)
{
    load(entry, edit(read_file(keyfile(entry), 1024 * 1024), [&](GKeyFile *file) { write_servers(file, entry); }));
    save(entry);
}

std::set<std::string> active(const char *field)
{
    std::set<std::string> result;
    for (const auto &line : lines(run({"nmcli", "-t", "-f", "UUID,STATE", "connection", "show", "--active"}).out)) {
        const auto parts = split(line, ':');
        if (parts.size() == 2 && (parts[1] == field || (std::string(field) == "any" && parts[1] != "deactivating"))) result.insert(parts[0]);
    }
    return result;
}

unsigned long long counter(const std::string &device, const char *name)
{
    unsigned long long value = 0;
    std::ifstream("/sys/class/net/" + device + "/statistics/" + name) >> value;
    return value;
}

void report(int level, const std::string &text)
{
    openlog("nexora-vpn", 0, LOG_AUTH);
    syslog(level, "%s", text.c_str());
    closelog();
}

// Said before we stop a VPN ourselves, so that nobody is warned about it.
void stop(const Entry &entry)
{
    report(LOG_INFO, "vpn-asked");
    run({"nmcli", "--wait", "15", "connection", "down", "uuid", entry.uuid});
}

std::string field(const std::string &name, const std::string &uuid)
{
    return trim(run({"nmcli", "-e", "no", "-g", name, "connection", "show", "uuid", uuid}).out);
}

// NetworkManager starts WireGuard alone, on any network. With trusted networks,
// somebody has to look where we are first: that is "dispatch".
bool starts_alone(const Entry &entry) { return entry.automatic && entry.wireguard() && trusted().empty(); }

void write_start(const Entry &entry)
{
    if (!entry.wireguard()) return;
    load(entry, edit(read_file(keyfile(entry), 1024 * 1024), [&](GKeyFile *file) {
        g_key_file_set_string(file, "connection", "autoconnect", starts_alone(entry) ? "true" : "false");
    }));
}

void save_trusted(const std::vector<Network> &list)
{
    std::string text;
    for (const auto &network : list) text += network.uuid + "\t" + network.name + "\n";
    std::filesystem::create_directories("/var/lib/nexora-vpn");
    write_file(trusted_file, text, 0644);
    for (const auto &entry : entries())
        if (entry.automatic) write_start(entry);
    dispatch();
}

// Asks the kernel which way a packet would go. Nothing is sent.
// Our tunnels all have a name that starts with "nxv".
bool inside(const std::string &target, bool &route)
{
    const auto result = run({"ip", "-o", "route", "get", target});
    const auto parts = words(result.out);
    const auto device = std::find(parts.begin(), parts.end(), "dev");
    route = result.ok() && device != parts.end() && result.out.rfind("unreachable", 0) != 0 && result.out.rfind("blackhole", 0) != 0;
    return route && device + 1 != parts.end() && (device + 1)->rfind("nxv", 0) == 0;
}

}

Entry find(const std::string &text)
{
    const auto known = entries();
    for (const auto &entry : known)
        if (entry.uuid == text || entry.name == text) return entry;
    if (text.empty() && known.size() == 1) return known.front();
    if (text.empty())
        for (const auto &entry : known)
            if (entry.automatic) return entry;
    throw Error(known.empty() ? "Aucun VPN enregistré. Importe d'abord le fichier de ton fournisseur ou de ton serveur."
        : text.empty() ? "Précise le nom du VPN." : "VPN inconnu : " + text);
}

Entry import_profile(const std::string &path, const std::string &name, const Credentials &credentials, std::vector<std::string> &ignored)
{
    const std::string text = read_file(path, 512 * 1024);
    const std::filesystem::path file(path);
    const auto known = entries();
    const Lock lock = read_lock();
    Entry entry;
    entry.uuid = new_uuid();
    entry.device = free_device(known);
    entry.name = clean_name(name.empty() ? file.stem().string() : name);
    const std::string base = entry.name;
    for (int i = 2; std::any_of(known.begin(), known.end(), [&](const Entry &other) { return other.name == entry.name; }); i++)
        entry.name = base + " " + std::to_string(i);

    std::string content;
    if (lower(file.extension().string()) != ".ovpn" && lower(text).find("[interface]") != std::string::npos) {
        const WireGuard profile = parse_wireguard(text);
        ignored = profile.ignored;
        entry.protocol = "wireguard";
        const Coverage covered = coverage(profile);
        entry.ipv4 = covered.ipv4;
        entry.ipv6 = covered.ipv6;
        entry.dns = !profile.dns.empty();
        for (const auto &peer : profile.peers) entry.servers.push_back({peer.host, peer.port, "udp", ""});
        if (lock.enabled) pin(entry);
        content = edit(wireguard_keyfile(profile, entry.name, entry.uuid, entry.device), [&](GKeyFile *data) { write_servers(data, entry); });
    } else {
        const OpenVpn profile = parse_openvpn(text, file.has_parent_path() ? file.parent_path().string() : ".");
        ignored = profile.ignored;
        if (profile.asks_password && (credentials.user.empty() || credentials.password.empty()))
            throw Error("Ce VPN demande un nom d'utilisateur et un mot de passe.", 3);
        entry.protocol = "openvpn";
        entry.ipv4 = true;
        entry.servers = profile.servers;
        if (lock.enabled) pin(entry);

        std::filesystem::create_directories(secrets);
        chmod(secrets.c_str(), 0700);
        const PrivateFolder folder;
        const std::string source = folder.path() + "/" + entry.uuid + ".ovpn";
        write_file(source, profile.text, 0600);
        // The module copies the certificates into $HOME. We give it a folder that only
        // root can open, instead of the home of the person.
        const auto imported = run({"nmcli", "connection", "import", "--temporary", "type", "openvpn", "file", source}, {}, {{"HOME", secrets}});
        std::string temporary, location;
        for (const auto &line : lines(run({"nmcli", "-t", "-f", "NAME,UUID,FILENAME", "connection", "show"}).out)) {
            const auto parts = split(line, ':');
            if (parts.size() >= 3 && parts[0] == entry.uuid) temporary = parts[1], location = parts[2];
        }
        if (!imported.ok() || temporary.empty()) {
            delete_certificates(entry.uuid);
            throw Error("NetworkManager refuse ce fichier OpenVPN.");
        }
        content = read_file(location, 1024 * 1024);
        run({"nmcli", "connection", "delete", "uuid", temporary});
        content = edit(content, [&](GKeyFile *data) {
            g_key_file_set_string(data, "connection", "id", entry.name.c_str());
            g_key_file_set_string(data, "connection", "uuid", entry.uuid.c_str());
            g_key_file_set_string(data, "connection", "autoconnect", "false");
            g_key_file_remove_key(data, "connection", "permissions", nullptr);
            g_key_file_set_string(data, "vpn", "dev", entry.device.c_str());
            g_key_file_set_string(data, "vpn", "dev-type", "tun");
            g_key_file_set_string(data, "vpn", "persistent", "true");
            // A negative number means "only this DNS": the one of the router is left out.
            g_key_file_set_integer(data, "ipv4", "dns-priority", -50);
            g_key_file_set_integer(data, "ipv6", "dns-priority", -50);
            if (profile.asks_password) {
                g_key_file_set_string(data, "vpn", "username", credentials.user.c_str());
                g_key_file_set_string(data, "vpn", "password-flags", "0");
                g_key_file_set_string(data, "vpn-secrets", "password", credentials.password.c_str());
            }
            write_servers(data, entry);
        });
    }
    try {
        load(entry, content);
        save(entry);
    } catch (const Error &) {
        delete_certificates(entry.uuid);
        throw;
    }
    refresh_lock();
    return entry;
}

bool asks_password(const std::string &path)
{
    const std::filesystem::path file = path;
    try {
        const std::string text = read_file(path, 1024 * 1024);
        if (lower(file.extension().string()) != ".ovpn" && lower(text).find("[interface]") != std::string::npos) return false;
        return parse_openvpn(text, file.has_parent_path() ? file.parent_path().string() : ".").asks_password;
    } catch (const Error &) {
        // The import says what is wrong with the file.
        return false;
    }
}

void disconnect()
{
    const auto running = active("any");
    if (!running.empty()) report(LOG_INFO, "vpn-asked");
    for (const auto &entry : entries())
        if (running.count(entry.uuid) && !run({"nmcli", "--wait", "15", "connection", "down", "uuid", entry.uuid}).ok())
            throw Error("« " + entry.name + " » n'a pas pu être déconnecté.");
}

void connect(const Entry &entry)
{
    const auto running = active("any");
    for (const auto &other : entries())
        if (running.count(other.uuid)) stop(other);

    const auto result = run({"nmcli", "--wait", "45", "connection", "up", "uuid", entry.uuid});
    if (!result.ok()) {
        const std::string text = lower(result.err + result.out);
        if (text.find("secrets") != std::string::npos || text.find("password") != std::string::npos || text.find("login") != std::string::npos)
            throw Error("Le serveur refuse le nom d'utilisateur ou le mot de passe.", 5);
        if (text.find("not authorized") != std::string::npos) throw Error("Tu n'as pas le droit de changer la connexion réseau.");
        throw Error("La connexion à « " + entry.name + " » a échoué : le serveur ne répond pas ou refuse.", 4);
    }
    if (!entry.wireguard()) return;
    // WireGuard is "connected" as soon as it has its settings, even if the server is
    // dead. We only believe it once the server has sent something, within 10 seconds.
    for (int i = 0; i < 100; i++) {
        if (counter(entry.device, "rx_bytes") > 0) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    stop(entry);
    throw Error("Le serveur de « " + entry.name + " » ne répond pas. La connexion est arrêtée.", 4);
}

void remove(const Entry &entry)
{
    stop(entry);
    run({"nmcli", "connection", "delete", "uuid", entry.uuid});
    std::error_code problem;
    std::filesystem::remove(keyfile(entry), problem);
    delete_certificates(entry.uuid);
    forget(entry);
    refresh_lock();
}

void set_automatic(const Entry &chosen, bool automatic)
{
    for (auto entry : entries()) {
        const bool wanted = automatic && entry.uuid == chosen.uuid;
        if (entry.automatic == wanted || (!automatic && entry.uuid != chosen.uuid)) continue;
        entry.automatic = wanted;
        write_start(entry);
        save(entry);
    }
}

void rename(const Entry &chosen, const std::string &name)
{
    Entry entry = chosen;
    entry.name = clean_name(name);
    for (const auto &other : entries())
        if (other.name == entry.name && other.uuid != entry.uuid) throw Error("Un autre VPN s'appelle déjà « " + entry.name + " ».");
    load(entry, edit(read_file(keyfile(entry), 1024 * 1024), [&](GKeyFile *file) { g_key_file_set_string(file, "connection", "id", entry.name.c_str()); }));
    save(entry);
}

std::vector<Network> networks()
{
    std::vector<Network> result;
    for (const auto &line : lines(run({"nmcli", "-t", "-f", "UUID,TYPE", "connection", "show", "--active"}).out)) {
        const auto parts = split(line, ':');
        if (parts.size() != 2) continue;
        const bool wireless = parts[1] == "802-11-wireless";
        if (!wireless && parts[1] != "802-3-ethernet" && parts[1] != "gsm" && parts[1] != "cdma" && parts[1] != "bluetooth") continue;
        Network network {parts[0], clean_name(field("connection.id", parts[0])), wireless, true};
        if (wireless) {
            const std::string key = field("802-11-wireless-security.key-mgmt", parts[0]);
            network.secure = key == "sae" || key.rfind("wpa-", 0) == 0;
        }
        result.push_back(network);
    }
    return result;
}

std::vector<Network> trusted()
{
    std::vector<Network> result;
    std::ifstream file(trusted_file);
    for (std::string line; std::getline(file, line);) {
        const auto parts = split(line, '\t');
        if (parts.size() == 2 && g_uuid_string_is_valid(parts[0].c_str())) result.push_back({parts[0], parts[1], false, true});
    }
    return result;
}

// With two networks at once, both have to be trusted. The lock wins over all of
// this: it promised that nothing goes out without a VPN.
bool on_trusted_network()
{
    const auto list = trusted(), now = networks();
    if (list.empty() || now.empty() || read_lock().enabled) return false;
    return std::all_of(now.begin(), now.end(), [&](const Network &network) {
        return network.secure && std::any_of(list.begin(), list.end(), [&](const Network &known) { return known.uuid == network.uuid; });
    });
}

void trust(bool yes)
{
    const auto now = networks();
    if (now.empty()) throw Error("Ce PC n'est relié à aucun réseau.");
    auto list = trusted();
    for (const auto &network : now) {
        list.erase(std::remove_if(list.begin(), list.end(), [&](const Network &known) { return known.uuid == network.uuid; }), list.end());
        if (!yes) continue;
        // Anybody can open a Wi-Fi with the same name, and be "trusted" too.
        if (!network.secure) throw Error("« " + network.name + " » est un Wi-Fi sans mot de passe : n'importe qui peut l'imiter. NEXORA ne lui fait pas confiance.");
        list.push_back(network);
    }
    save_trusted(list);
}

void distrust(const std::string &name)
{
    auto list = trusted();
    const auto before = list.size();
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Network &known) { return known.name == name || known.uuid == name; }), list.end());
    if (list.size() == before) throw Error("Ce réseau n'est pas dans la liste : " + name);
    save_trusted(list);
}

double read_ping(const std::string &text)
{
    // "rtt min/avg/max/mdev = 11.2/12.5/14.0/0.9 ms"
    const auto at = text.find("min/avg/max");
    const auto equal = at == std::string::npos ? at : text.find("= ", at);
    const auto slash = equal == std::string::npos ? equal : text.find('/', equal);
    if (slash == std::string::npos) return -1;
    const double value = g_ascii_strtod(text.c_str() + slash + 1, nullptr);
    return value > 0 ? value : -1;
}

std::vector<Speed> by_speed()
{
    std::vector<Speed> result;
    for (const auto &entry : entries()) result.push_back({entry, -1});
    // The lock would stop these packets.
    if (!read_lock().enabled) {
        std::vector<std::future<double>> answers;
        for (const auto &item : result)
            answers.push_back(std::async(std::launch::async, [host = item.entry.servers.front().target()] {
                return read_ping(run({"ping", "-n", "-q", "-c", "3", "-i", "0.2", "-W", "1", "-w", "3", "--", host}).out);
            }));
        for (std::size_t i = 0; i < result.size(); i++) result[i].delay = answers[i].get();
    }
    std::stable_sort(result.begin(), result.end(), [](const Speed &a, const Speed &b) { return a.delay >= 0 && (b.delay < 0 || a.delay < b.delay); });
    return result;
}

Speed connect_fastest()
{
    if (state().active) throw Error("Déconnecte d'abord le VPN : la mesure passerait par lui.");
    const auto list = by_speed();
    if (list.empty()) throw Error("Aucun VPN enregistré. Importe d'abord le fichier de ton fournisseur ou de ton serveur.");
    // A server may answer a ping and refuse us. Three tries, not a hundred.
    for (std::size_t i = 0; i < list.size(); i++) {
        try {
            connect(list[i].entry);
            return list[i];
        } catch (const Error &error) {
            if (error.code() != 4 || i + 1 == list.size() || i == 2) throw;
        }
    }
    throw Error("Aucun serveur ne répond.", 4);
}

void event(bool up, const std::string &uuid)
{
    for (const auto &entry : entries()) {
        if (entry.uuid != uuid) continue;
        std::error_code problem;
        const std::string file = clock_folder + "/" + uuid;
        if (up) {
            std::filesystem::create_directories(clock_folder, problem);
            write_file(file, std::to_string(std::time(nullptr)) + "\n", 0644);
        } else {
            std::filesystem::remove(file, problem);
            report(LOG_WARNING, "vpn-down: " + entry.name);
        }
    }
}

long long since(const Entry &entry)
{
    long long value = 0;
    std::ifstream(clock_folder + "/" + entry.uuid) >> value;
    return value > 0 && value <= std::time(nullptr) ? value : 0;
}

std::string duration(long long seconds)
{
    const long long minutes = seconds / 60, hours = minutes / 60, days = hours / 24;
    if (minutes < 1) return "moins d'une minute";
    if (hours < 1) return std::to_string(minutes) + " min";
    if (days < 1) return std::to_string(hours) + " h " + std::to_string(minutes % 60) + " min";
    return std::to_string(days) + (days > 1 ? " jours " : " jour ") + std::to_string(hours % 24) + " h";
}

// Called at each network change. OpenVPN needs a network that is already up, so
// NetworkManager cannot start it alone as it does with WireGuard.
void dispatch()
{
    const auto running = active("any");
    const auto known = entries();
    if (on_trusted_network()) {
        for (const auto &entry : known)
            if (entry.automatic && running.count(entry.uuid)) stop(entry);
        return;
    }
    if (std::any_of(known.begin(), known.end(), [&](const Entry &entry) { return running.count(entry.uuid) > 0; })) return;
    for (const auto &entry : known)
        if (entry.automatic && !starts_alone(entry)) run({"nmcli", "--wait", "0", "connection", "up", "uuid", entry.uuid});
}

State state()
{
    State result;
    const auto ready = active("activated"), running = active("any");
    for (const auto &entry : entries()) {
        if (!running.count(entry.uuid)) continue;
        result.active = true;
        result.entry = entry;
        result.received = counter(entry.device, "rx_bytes");
        result.sent = counter(entry.device, "tx_bytes");
        result.ready = ready.count(entry.uuid) && (!entry.wireguard() || result.received > 0);
        break;
    }
    return result;
}

Leaks leaks()
{
    Leaks result;
    result.locked = read_lock().enabled;
    result.tunnel4 = inside("1.1.1.1", result.route4);
    result.tunnel6 = inside("2606:4700:4700::1111", result.route6);
    std::ifstream file("/etc/resolv.conf");
    for (std::string line; std::getline(file, line);) {
        const auto parts = words(line);
        if (parts.size() < 2 || parts[0] != "nameserver") continue;
        bool route = false;
        if (parts[1].rfind("127.", 0) == 0 || parts[1] == "::1") result.dns_local.push_back(parts[1]);
        else (inside(parts[1], route) ? result.dns_inside : result.dns_outside).push_back(parts[1]);
    }
    return result;
}

void protect(bool lan)
{
    auto known = entries();
    if (known.empty()) throw Error("Importe d'abord un VPN : sans lui, Internet serait entièrement bloqué.");
    // All addresses first: if one is missing, we stop before touching anything.
    for (auto &entry : known) pin(entry);
    for (const auto &entry : known) rewrite(entry);
    enable_lock(all_servers(known), lan);
}

void unprotect()
{
    disable_lock();
    for (auto entry : entries()) {
        for (auto &server : entry.servers) server.pinned.clear();
        rewrite(entry);
    }
}

bool restore_protection()
{
    const Lock lock = read_lock();
    return !lock.enabled || apply_lock(all_servers(entries()), lock.lan);
}

}
