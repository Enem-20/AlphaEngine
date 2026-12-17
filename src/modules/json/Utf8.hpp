#ifndef ALPHA_JSON_UTF8_P_HPP
#define ALPHA_JSON_UTF8_P_HPP

#include <string_view>

namespace Alpha::Json {
    inline bool consumeUtf8(std::string_view input, std::size_t& pos) {
        const unsigned char lead = input[pos];
        if (lead < 0xc2 || lead > 0xf4) return false;
        const std::size_t length = lead < 0xe0 ? 2 : lead < 0xf0 ? 3 : 4;
        if (input.size() - pos < length) return false;
        for (std::size_t i = 1; i < length; ++i) {
            if ((input[pos + i] & 0xc0) != 0x80) return false;
        }
        const unsigned char second = input[pos + 1];
        if ((lead == 0xe0 && second < 0xa0) || (lead == 0xed && second >= 0xa0) ||
            (lead == 0xf0 && second < 0x90) || (lead == 0xf4 && second >= 0x90)) return false;
        pos += length;
        return true;
    }
}

#endif
