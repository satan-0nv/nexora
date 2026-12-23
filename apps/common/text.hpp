#pragma once

#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace nexora {

class Error : public std::runtime_error {
public:
    explicit Error(const std::string &message, int code = 1) : std::runtime_error(message), code_(code) {}
    int code() const noexcept { return code_; }

private:
    int code_;
};

std::string trim(std::string_view text);
std::string lower(std::string_view text);
std::vector<std::string> split(std::string_view text, char separator);
std::vector<std::string> lines(std::string_view text);
std::vector<std::string> words(std::string_view text);
bool number(std::string_view text, long low, long high, long &value);
bool address(std::string_view text, int &family);
bool network(std::string_view text, int &family);
bool hostname(std::string_view text);
std::map<std::string, std::string> pairs(std::string_view text);

}
