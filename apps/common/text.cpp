#include "common/text.hpp"

#include <arpa/inet.h>
#include <cctype>
#include <charconv>

namespace nexora {

std::string trim(std::string_view text)
{
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) return {};
    return std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
}

std::string lower(std::string_view text)
{
    std::string result(text);
    for (char &c : result) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return result;
}

// Empty parts are dropped: "a,,b" gives two values.
std::vector<std::string> split(std::string_view text, char separator)
{
    std::vector<std::string> result;
    while (true) {
        const auto at = text.find(separator);
        auto part = trim(text.substr(0, at));
        if (!part.empty()) result.push_back(std::move(part));
        if (at == std::string_view::npos) return result;
        text.remove_prefix(at + 1);
    }
}

std::vector<std::string> lines(std::string_view text)
{
    std::vector<std::string> result;
    while (!text.empty()) {
        const auto at = text.find('\n');
        auto line = text.substr(0, at);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        result.emplace_back(line);
        if (at == std::string_view::npos) break;
        text.remove_prefix(at + 1);
    }
    return result;
}

// Cuts a line the way OpenVPN does, with quotes and backslashes.
std::vector<std::string> words(std::string_view text)
{
    std::vector<std::string> result;
    std::string word;
    char quote = 0;
    bool open = false;
    for (std::size_t i = 0; i < text.size(); i++) {
        const char c = text[i];
        if (quote) {
            if (c == quote) quote = 0;
            else word += c;
        } else if (c == '"' || c == '\'') {
            quote = c;
            open = true;
        } else if (c == '\\' && i + 1 < text.size()) {
            word += text[++i];
            open = true;
        } else if (c == ' ' || c == '\t') {
            if (open || !word.empty()) result.push_back(std::move(word));
            word.clear();
            open = false;
        } else {
            word += c;
        }
    }
    if (open || !word.empty()) result.push_back(std::move(word));
    return result;
}

bool number(std::string_view text, long low, long high, long &value)
{
    const auto [end, problem] = std::from_chars(text.data(), text.data() + text.size(), value);
    return problem == std::errc() && end == text.data() + text.size() && value >= low && value <= high;
}

bool address(std::string_view text, int &family)
{
    unsigned char buffer[16];
    const std::string value(text);
    for (const int candidate : {AF_INET, AF_INET6}) {
        if (inet_pton(candidate, value.c_str(), buffer) == 1) {
            family = candidate;
            return true;
        }
    }
    return false;
}

// "10.0.0.1" and "10.0.0.0/8" are both fine.
bool network(std::string_view text, int &family)
{
    const auto slash = text.find('/');
    if (!address(text.substr(0, slash), family)) return false;
    long prefix = 0;
    return slash == std::string_view::npos || number(text.substr(slash + 1), 0, family == AF_INET ? 32 : 128, prefix);
}

bool hostname(std::string_view text)
{
    if (text.empty() || text.size() > 253 || text.front() == '-' || text.front() == '.' || text.back() == '-') return false;
    std::size_t label = 0;
    for (const char c : text) {
        if (c == '.') {
            if (label == 0) return false;
            label = 0;
        } else {
            // "_" is not allowed in theory, but real servers have it in their name.
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') return false;
            if (++label > 63) return false;
        }
    }
    return true;
}

std::map<std::string, std::string> pairs(std::string_view text)
{
    std::map<std::string, std::string> result;
    for (const auto &line : lines(text)) {
        const auto at = line.find('=');
        if (at != std::string::npos) result[line.substr(0, at)] = line.substr(at + 1);
    }
    return result;
}

}
