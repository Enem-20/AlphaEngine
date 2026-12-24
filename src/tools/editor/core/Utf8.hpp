#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace Editor::Utf8 {
inline bool next(std::string_view& text, char32_t& codepoint) noexcept {
    if (text.empty()) return false;
    const auto first = static_cast<std::uint8_t>(text.front());
    std::size_t length{};
    if (first < 0x80) {
        codepoint = first;
        length = 1;
    } else if ((first & 0xe0) == 0xc0) {
        codepoint = first & 0x1f;
        length = 2;
    } else if ((first & 0xf0) == 0xe0) {
        codepoint = first & 0x0f;
        length = 3;
    } else if ((first & 0xf8) == 0xf0) {
        codepoint = first & 0x07;
        length = 4;
    } else {
        text.remove_prefix(1);
        return false;
    }
    if (text.size() < length) {
        text.remove_prefix(1);
        return false;
    }
    for (std::size_t i = 1; i < length; ++i) {
        const auto byte = static_cast<std::uint8_t>(text[i]);
        if ((byte & 0xc0) != 0x80) {
            text.remove_prefix(1);
            return false;
        }
        codepoint = (codepoint << 6) | (byte & 0x3f);
    }
    const bool valid = !(length == 2 && codepoint < 0x80) &&
                       !(length == 3 && codepoint < 0x800) &&
                       !(length == 4 && codepoint < 0x10000) &&
                       !(codepoint >= 0xd800 && codepoint <= 0xdfff) &&
                       codepoint <= 0x10ffff;
    text.remove_prefix(length);
    return valid;
}

inline void append(std::string& text, char32_t codepoint) {
    if (codepoint > 0x10ffff || (codepoint >= 0xd800 && codepoint <= 0xdfff))
        codepoint = 0xfffd;
    if (codepoint < 0x80) {
        text.push_back(static_cast<char>(codepoint));
    } else if (codepoint < 0x800) {
        text.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
        text.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else if (codepoint < 0x10000) {
        text.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
        text.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        text.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else {
        text.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
        text.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
        text.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        text.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    }
}
}
