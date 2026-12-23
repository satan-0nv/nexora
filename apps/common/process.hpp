#pragma once

#include <map>
#include <string>
#include <vector>

namespace nexora {

struct Result {
    int code = -1;
    std::string out;
    std::string err;
    bool ok() const { return code == 0; }
};

Result run(const std::vector<std::string> &command, const std::string &input = {}, const std::map<std::string, std::string> &environment = {});

}
