#pragma once

#include "vpn/store.hpp"

#include <string>
#include <vector>

namespace nexora::vpn {

struct Credentials {
    std::string user;
    std::string password;
};

struct State {
    bool active = false;
    bool ready = false;
    Entry entry;
    unsigned long long received = 0;
    unsigned long long sent = 0;
};

struct Leaks {
    bool tunnel4 = false;
    bool tunnel6 = false;
    bool route4 = false;
    bool route6 = false;
    bool locked = false;
    std::vector<std::string> dns_inside;
    std::vector<std::string> dns_outside;
    std::vector<std::string> dns_local;
};

// A real network, by cable or by Wi-Fi, that the PC uses now.
struct Network {
    std::string uuid;
    std::string name;
    bool wireless = false;
    bool secure = true;
};

struct Speed {
    Entry entry;
    double delay = -1; // milliseconds, or nothing when the server does not say
};

Entry find(const std::string &text);
// Whether this file needs a user name, to ask for it before anything is changed.
bool asks_password(const std::string &path);
Entry import_profile(const std::string &path, const std::string &name, const Credentials &credentials, std::vector<std::string> &ignored);
void connect(const Entry &entry);
void disconnect();
void remove(const Entry &entry);
void set_automatic(const Entry &entry, bool automatic);
void rename(const Entry &entry, const std::string &name);
void dispatch();

// On a trusted network, at home for instance, the automatic VPN stays off.
std::vector<Network> networks();
std::vector<Network> trusted();
bool on_trusted_network();
void trust(bool yes);
void distrust(const std::string &name);

// The closest server first. The ones that do not answer a ping are at the end.
std::vector<Speed> by_speed();
Speed connect_fastest();

// What NetworkManager reports: since when a VPN is up, and that one went down.
void event(bool up, const std::string &uuid);
long long since(const Entry &entry);
std::string duration(long long seconds);
// The time in the last line of ping, or -1.
double read_ping(const std::string &text);
State state();
Leaks leaks();
void protect(bool lan);
void unprotect();
bool restore_protection();

}
