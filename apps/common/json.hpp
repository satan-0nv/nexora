#pragma once

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace nexora {

// What other programs answer when they are asked for JSON. Reading a value that
// is not there gives an empty one: the callers check what they need.
class Json {
public:
    enum class Kind { none, truth, number, text, list, object };

    static Json read(std::string_view text);

    Kind kind = Kind::none;
    bool truth = false;
    double number = 0;
    std::string text;
    std::vector<Json> list;
    std::map<std::string, Json> object;

    const Json &operator[](const std::string &name) const;
    // Programs do not agree on how to write numbers and yes or no: "8:0", 1, true.
    std::string words() const;
    long long whole() const;
    bool yes() const;
};

}
