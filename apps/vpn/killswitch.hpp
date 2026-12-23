#pragma once

#include "vpn/profile.hpp"

#include <string>
#include <vector>

namespace nexora::vpn {

struct Lock {
    bool enabled = false;
    bool lan = false;
};

Lock read_lock();
std::string lock_rules(const std::vector<Server> &servers, bool lan);
bool lock_loaded();
void enable_lock(const std::vector<Server> &servers, bool lan);
void disable_lock();
bool apply_lock(const std::vector<Server> &servers, bool lan);

}
