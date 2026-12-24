#pragma once

#include "shield/judge.hpp"

#include <string>

namespace nexora::shield {

// The same sentence in the terminal, the window and the notification.
std::string title(Kind kind);
std::string sentence(Kind kind, const std::string &program, const std::string &about, unsigned files, bool kept);

// A path that survives a line of text, whatever its bytes, and back.
std::string to_uri(const std::string &path);
std::string from_uri(const std::string &text);

}
