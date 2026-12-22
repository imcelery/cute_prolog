#pragma once

#include <optional>
#include <array>
#include <string>
#include <string_view>
#include <map>
#include <vector>

namespace prolog {
struct LexicalFlags {
    std::array<int, 128> conversion{};
    std::map<int, int> unicode_conversion;
    bool convert = false;
    bool escapes = true;

    int character(int value) const {
        if (!convert || value < 0) return value;
        if (value < 128) return conversion[value] ? conversion[value] - 1 : value;
        if (const auto found = unicode_conversion.find(value); found != unicode_conversion.end()) return found->second;
        return value;
    }

    void set_conversion(int from, int to) {
        if (from < 128) conversion[from] = from == to ? 0 : to + 1;
        else if (from == to) unicode_conversion.erase(from);
        else unicode_conversion.insert_or_assign(from, to);
    }

    std::vector<std::pair<int, int>> conversions() const {
        std::vector<std::pair<int, int>> entries;
        for (int i = 0; i < 128; ++i) if (conversion[i]) entries.emplace_back(i, conversion[i] - 1);
        entries.insert(entries.end(), unicode_conversion.begin(), unicode_conversion.end());
        return entries;
    }
};

struct Character { int code; std::size_t width; };

inline std::optional<Character> decode(std::string_view text) {
    if (text.empty()) return std::nullopt;
    const auto first = static_cast<unsigned char>(text.front());
    if (first < 0x80) return Character{first, 1};
    std::size_t count;
    int code;
    int minimum;
    if (first >= 0xc2 && first <= 0xdf) { count = 2; code = first & 0x1f; minimum = 0x80; }
    else if (first >= 0xe0 && first <= 0xef) { count = 3; code = first & 0x0f; minimum = 0x800; }
    else if (first >= 0xf0 && first <= 0xf4) { count = 4; code = first & 7; minimum = 0x10000; }
    else return std::nullopt;
    if (text.size() < count) return std::nullopt;
    for (std::size_t i = 1; i < count; ++i) {
        const auto next = static_cast<unsigned char>(text[i]);
        if ((next & 0xc0) != 0x80) return std::nullopt;
        code = (code << 6) | (next & 0x3f);
    }
    if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return std::nullopt;
    return Character{code, count};
}

inline std::string encode(int code) {
    if (code < 0 || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return {};
    if (code < 0x80) return std::string(1, static_cast<char>(code));
    const std::size_t count = code < 0x800 ? 2 : code < 0x10000 ? 3 : 4;
    std::string text(count, '\0');
    for (auto i = count - 1; i > 0; --i) {
        text[i] = static_cast<char>(0x80 | (code & 0x3f));
        code >>= 6;
    }
    text[0] = static_cast<char>((count == 2 ? 0xc0 : count == 3 ? 0xe0 : 0xf0) | code);
    return text;
}

}
