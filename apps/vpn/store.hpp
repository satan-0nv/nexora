#pragma once

#include "vpn/profile.hpp"

#include <string>
#include <sys/types.h>
#include <vector>

namespace nexora::vpn {

struct Entry {
    std::string uuid;
    std::string name;
    std::string protocol;
    std::string device;
    bool automatic = false;
    bool ipv4 = false;
    bool ipv6 = false;
    bool dns = false;
    std::vector<Server> servers;

    bool wireguard() const { return protocol == "wireguard"; }
};

class PrivateFolder {
public:
    PrivateFolder();
    ~PrivateFolder();
    PrivateFolder(const PrivateFolder &) = delete;
    PrivateFolder &operator=(const PrivateFolder &) = delete;
    const std::string &path() const { return path_; }

private:
    std::string path_;
};

std::string read_file(const std::string &path, std::size_t limit);
void write_file(const std::string &path, const std::string &text, mode_t mode);

std::string serialize(const Entry &entry);
Entry deserialize(const std::string &text);
std::vector<Entry> entries();
void save(const Entry &entry);
void forget(const Entry &entry);
std::string free_device(const std::vector<Entry> &known);
std::string clean_name(const std::string &text);

}
