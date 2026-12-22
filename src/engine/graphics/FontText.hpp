#pragma once

#include <cstdint>
#include <string_view>

namespace Alpha::Engine::UI::bmfont {
inline bool scalar(std::uint32_t n) { return n <= 0x10ffff && (n < 0xd800 || n > 0xdfff); }

inline bool decode(std::string_view& text, std::uint32_t& code) {
    const auto lead = static_cast<unsigned char>(text.front());
    text.remove_prefix(1);
    if (lead < 0x80) {
        code = lead;
        return true;
    }
    if (lead < 0xc2 || lead > 0xf4)
        return false;
    const unsigned length = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
    if (text.size() < length)
        return false;
    code = lead & (0x3fu >> length);
    for (unsigned i = 0; i < length; ++i) {
        const auto byte = static_cast<unsigned char>(text[i]);
        if ((byte & 0xc0) != 0x80)
            return false;
        code = (code << 6) | (byte & 63);
    }
    text.remove_prefix(length);
    return scalar(code) && (length < 2 || code >= 0x800) && (length < 3 || code >= 0x10000);
}
}
