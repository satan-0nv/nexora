#pragma once

#include <functional>
#include <string>
#include <vector>

namespace nexora {

using Done = std::function<void(int, std::string, std::string)>;

// Runs a program without freezing the window, then calls "done" with its exit
// code, its output and its errors.
void start(const std::vector<std::string> &command, const std::string &input, Done done);

}
