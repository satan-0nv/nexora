#include "common/json.hpp"
#include "common/text.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace nexora {

namespace {

class Reader {
public:
    explicit Reader(std::string_view text) : text_(text) {}

    Json all()
    {
        Json result = value(0);
        blank();
        if (at_ != text_.size()) wrong();
        return result;
    }

private:
    std::string_view text_;
    std::size_t at_ = 0;

    [[noreturn]] void wrong() const { throw Error("Réponse illisible (JSON, caractère " + std::to_string(at_) + ")"); }
    void blank()
    {
        while (at_ < text_.size() && (text_[at_] == ' ' || text_[at_] == '\t' || text_[at_] == '\n' || text_[at_] == '\r')) at_++;
    }
    char peek() const { return at_ < text_.size() ? text_[at_] : '\0'; }
    bool take(char wanted)
    {
        blank();
        if (peek() != wanted) return false;
        at_++;
        return true;
    }
    bool word(std::string_view wanted)
    {
        if (text_.substr(at_, wanted.size()) != wanted) return false;
        at_ += wanted.size();
        return true;
    }

    unsigned four()
    {
        if (at_ + 4 > text_.size()) wrong();
        unsigned code = 0;
        for (int i = 0; i < 4; i++) {
            const char letter = text_[at_++];
            const int digit = letter >= '0' && letter <= '9' ? letter - '0' : letter >= 'a' && letter <= 'f' ? letter - 'a' + 10 : letter >= 'A' && letter <= 'F' ? letter - 'A' + 10 : -1;
            if (digit < 0) wrong();
            code = code * 16 + static_cast<unsigned>(digit);
        }
        return code;
    }

    static void add(std::string &out, std::uint32_t code)
    {
        const auto byte = [&](std::uint32_t value) { out += static_cast<char>(value); };
        if (code < 0x80) byte(code);
        else if (code < 0x800) { byte(0xC0 | code >> 6); byte(0x80 | (code & 63)); }
        else if (code < 0x10000) { byte(0xE0 | code >> 12); byte(0x80 | (code >> 6 & 63)); byte(0x80 | (code & 63)); }
        else { byte(0xF0 | code >> 18); byte(0x80 | (code >> 12 & 63)); byte(0x80 | (code >> 6 & 63)); byte(0x80 | (code & 63)); }
    }

    std::string text()
    {
        std::string result;
        at_++;
        while (true) {
            if (at_ >= text_.size()) wrong();
            const char letter = text_[at_++];
            if (letter == '"') return result;
            if (letter != '\\') { result += letter; continue; }
            switch (at_ < text_.size() ? text_[at_++] : '\0') {
            case '"': result += '"'; break;
            case '\\': result += '\\'; break;
            case '/': result += '/'; break;
            case 'b': result += '\b'; break;
            case 'f': result += '\f'; break;
            case 'n': result += '\n'; break;
            case 'r': result += '\r'; break;
            case 't': result += '\t'; break;
            case 'u': {
                std::uint32_t code = four();
                // The letters beyond 65535 are written as two halves.
                if (code >= 0xD800 && code < 0xDC00 && word("\\u")) {
                    const std::uint32_t low = four();
                    code = low >= 0xDC00 && low < 0xE000 ? 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00) : 0xFFFD;
                }
                add(result, code >= 0xD800 && code < 0xE000 ? 0xFFFD : code);
                break;
            }
            default: wrong();
            }
        }
    }

    Json value(int depth)
    {
        // A file made to hurt could go down for ever.
        if (depth > 100) wrong();
        blank();
        Json result;
        switch (peek()) {
        case '{':
            result.kind = Json::Kind::object;
            at_++;
            if (take('}')) return result;
            do {
                blank();
                if (peek() != '"') wrong();
                std::string name = text();
                if (!take(':')) wrong();
                result.object[std::move(name)] = value(depth + 1);
            } while (take(','));
            if (!take('}')) wrong();
            return result;
        case '[':
            result.kind = Json::Kind::list;
            at_++;
            if (take(']')) return result;
            do result.list.push_back(value(depth + 1)); while (take(','));
            if (!take(']')) wrong();
            return result;
        case '"':
            result.kind = Json::Kind::text;
            result.text = text();
            return result;
        case 't': case 'f':
            result.kind = Json::Kind::truth;
            result.truth = word("true");
            if (!result.truth && !word("false")) wrong();
            return result;
        case 'n':
            if (!word("null")) wrong();
            return result;
        default: {
            const std::size_t begin = at_;
            while (at_ < text_.size() && std::string_view("+-.eE0123456789").find(text_[at_]) != std::string_view::npos) at_++;
            const std::string digits(text_.substr(begin, at_ - begin));
            char *end = nullptr;
            result.kind = Json::Kind::number;
            result.number = std::strtod(digits.c_str(), &end);
            if (digits.empty() || *end || !std::isfinite(result.number)) wrong();
            return result;
        }
        }
    }
};

}

Json Json::read(std::string_view text) { return Reader(text).all(); }

const Json &Json::operator[](const std::string &name) const
{
    static const Json nothing;
    const auto found = object.find(name);
    return found == object.end() ? nothing : found->second;
}

std::string Json::words() const
{
    if (kind == Kind::text) return text;
    if (kind == Kind::truth) return truth ? "true" : "false";
    if (kind == Kind::number) return std::to_string(whole());
    return "";
}

long long Json::whole() const
{
    const double value = kind == Kind::text ? std::strtod(text.c_str(), nullptr) : number;
    return std::isfinite(value) && std::abs(value) < 9e18 ? static_cast<long long>(value) : 0;
}

bool Json::yes() const { return kind == Kind::truth ? truth : kind == Kind::number ? number != 0 : text == "1" || text == "true"; }

}
