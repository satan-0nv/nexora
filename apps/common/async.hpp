#pragma once

#include <functional>
#include <string>
#include <vector>

struct _GSubprocess;

namespace nexora {

using Done = std::function<void(int, std::string, std::string)>;

// Runs a program without freezing the window, then calls "done" with its exit
// code, its output and its errors.
void start(const std::vector<std::string> &command, const std::string &input, Done done);

// For a long task: gives each line as soon as it is written. The answer is valid
// until "done" is called, to stop the program before its end.
using Line = std::function<void(const std::string &)>;
::_GSubprocess *follow(const std::vector<std::string> &command, Line line, Done done);

}
