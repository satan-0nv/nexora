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

Entry find(const std::string &text);
Entry import_profile(const std::string &path, const std::string &name, const Credentials &credentials, std::vector<std::string> &ignored);
void connect(const Entry &entry);
void disconnect();
void remove(const Entry &entry);
void set_automatic(const Entry &entry, bool automatic);
void dispatch();
State state();
Leaks leaks();
void protect(bool lan);
void unprotect();
bool restore_protection();

}
