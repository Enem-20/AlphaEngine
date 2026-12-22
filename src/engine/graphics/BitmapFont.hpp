#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/FontText.hpp>
#include <string_view>
#include <unordered_map>
#include <cstdint>
#include <charconv>
#include <cmath>

namespace Alpha::Engine::UI {
namespace bmfont {
using Token = std::string_view;
inline constexpr auto space = " \t\r";

inline Token trim(Token s) {
    auto start = s.find_first_not_of(space);
    return start == s.npos ? Token{} : s.substr(start);
}

inline Token pop(Token& s, char delimiter) {
    auto end = s.find(delimiter);
    Token result = s.substr(0, end);
    s.remove_prefix(end == s.npos ? s.size() : end + 1);
    return result;
}

inline Token attribute(Token line, Token key) {
    while (!(line = trim(line)).empty()) {
        auto name = pop(line, '=');
        line = trim(line);
        Token value;
        if (line.starts_with('"')) {
            line.remove_prefix(1);
            if (line.find('"') == line.npos)
                return {};
            value = pop(line, '"');
        } else {
            value = line.substr(0, line.find_first_of(space));
            line.remove_prefix(value.size());
        }
        if (name == key)
            return value;
    }
    return {};
}

inline bool number(Token line, Token key, int& result) {
    const auto token = attribute(line, key);
    if (token.empty())
        return false;
    auto [p, ec] = std::from_chars(token.data(), token.data() + token.size(), result);
    return ec == std::errc{} && p == token.data() + token.size();
}

inline std::uint64_t pair(std::uint32_t a, std::uint32_t b) { return (std::uint64_t(a) << 32) | b; }
}

struct BitmapFont {
    struct Glyph {
        int x, y, width, height, offsetX, offsetY, advance;
    };
    int em{}, lineHeight{}, width{}, height{};
    std::string texture;
    std::unordered_map<std::uint32_t, Glyph> glyphs;
    std::unordered_map<std::uint64_t, int> kerning;

    static Result<BitmapFont> parse(std::string_view path, std::string_view data);
};

inline Result<BitmapFont> BitmapFont::parse(std::string_view path, std::string_view data) {
    using namespace bmfont;
    if (data.empty() || data.contains('\0'))
        return fail("Invalid bitmap font data");
    BitmapFont face;
    Token page;
    int count = -1, pairs = -1;
    if (data.starts_with("\xef\xbb\xbf"))
        data.remove_prefix(3);
    while (!data.empty()) {
        Token line = trim(pop(data, '\n'));
        auto kind = line.substr(0, line.find_first_of(space));
        line.remove_prefix(kind.size());
        if (kind == "info") {
            if (!number(line, "size", face.em) || !face.em || face.em < -65535 || face.em > 65535)
                return fail("Invalid BMFont size");
            face.em = std::abs(face.em);
        } else if (kind == "common") {
            int pages;
            if (!number(line, "scaleW", face.width) || face.width <= 0 || face.width > 65535 ||
                !number(line, "scaleH", face.height) || face.height <= 0 || face.height > 65535 ||
                !number(line, "lineHeight", face.lineHeight) || face.lineHeight <= 0 ||
                face.lineHeight > 65535 || !number(line, "pages", pages) || pages != 1 ||
                attribute(line, "packed") == "1")
                return fail("Expected an unpacked one-page BMFont");
        } else if (kind == "page") {
            int id;
            if (!page.empty() || !number(line, "id", id) || id)
                return fail("Invalid BMFont page");
            page = attribute(line, "file");
            if (page.empty() || page == "." || page == ".." || page.find_first_of("/\\:") != page.npos)
                return fail("Expected a font atlas beside its .fnt file");
        } else if (kind == "chars") {
            if (!number(line, "count", count) || count < 1)
                return fail("Invalid character count");
        } else if (kind == "char") {
            Glyph g{};
            int id, index;
            if (!number(line, "id", id) || !scalar(id) || !number(line, "page", index) || index ||
                !number(line, "x", g.x) || !number(line, "y", g.y) || g.x < 0 || g.y < 0 ||
                !number(line, "width", g.width) || !number(line, "height", g.height) || g.width < 0 ||
                g.height < 0 || g.x > face.width - g.width || g.y > face.height - g.height ||
                !number(line, "xoffset", g.offsetX) || !number(line, "yoffset", g.offsetY) ||
                !number(line, "xadvance", g.advance) || !face.glyphs.emplace(id, g).second)
                return fail("Invalid or duplicate BMFont glyph");
        } else if (kind == "kernings") {
            if (!number(line, "count", pairs) || pairs < 0)
                return fail("Invalid kerning count");
        } else if (kind == "kerning") {
            int a, b, amount;
            if (!number(line, "first", a) || !scalar(a) || !number(line, "second", b) || !scalar(b) ||
                !number(line, "amount", amount) || !face.kerning.emplace(pair(a, b), amount).second)
                return fail("Invalid or duplicate kerning pair");
        }
    }
    if (!face.em || !face.lineHeight || page.empty() || std::size_t(count) != face.glyphs.size() ||
        (pairs >= 0 && std::size_t(pairs) != face.kerning.size()))
        return fail("Incomplete BMFont descriptor");
    const auto folder = path.substr(0, path.find_last_of("/\\") + 1);
    face.texture = std::string(folder).append(page);
    return face;
}
}
