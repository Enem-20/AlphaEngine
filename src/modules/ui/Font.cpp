#include "Font.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>

namespace Alpha::Engine::UI {
namespace {
using Token = std::string_view;
constexpr auto space = " \t\r";

Token trim(Token s) {
    auto start = s.find_first_not_of(space);
    return start == s.npos ? Token{} : s.substr(start);
}

Token pop(Token& s, char delimiter) {
    auto end = s.find(delimiter);
    Token result = s.substr(0, end);
    s.remove_prefix(end == s.npos ? s.size() : end + 1);
    return result;
}

Token attribute(Token line, Token key) {
    while (!(line = trim(line)).empty()) {
        auto name = pop(line, '=');
        line = trim(line);
        Token value;
        if (line.starts_with('"')) {
            line.remove_prefix(1);
            if (line.find('"') == line.npos) return {};
            value = pop(line, '"');
        } else {
            value = line.substr(0, line.find_first_of(space));
            line.remove_prefix(value.size());
        }
        if (name == key) return value;
    }
    return {};
}

bool number(Token line, Token key, int& result) {
    const auto token = attribute(line, key);
    if (token.empty()) return false;
    auto [p, ec] = std::from_chars(token.data(), token.data() + token.size(), result);
    return ec == std::errc{} && p == token.data() + token.size();
}

bool scalar(std::uint32_t n) {
    return n <= 0x10ffff && (n < 0xd800 || n > 0xdfff);
}

std::uint64_t pair(std::uint32_t a, std::uint32_t b) {
    return (std::uint64_t(a) << 32) | b;
}

bool decode(Token& text, std::uint32_t& code) {
    const auto lead = static_cast<unsigned char>(text.front());
    text.remove_prefix(1);
    if (lead < 0x80) {
        code = lead;
        return true;
    }
    if (lead < 0xc2 || lead > 0xf4) return false;
    const unsigned length = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
    if (text.size() < length) return false;
    code = lead & (0x3fu >> length);
    for (unsigned i = 0; i < length; ++i) {
        const auto byte = static_cast<unsigned char>(text[i]);
        if ((byte & 0xc0) != 0x80) return false;
        code = (code << 6) | (byte & 63);
    }
    text.remove_prefix(length);
    return scalar(code) && (length < 2 || code >= 0x800) && (length < 3 || code >= 0x10000);
}
}

Result<Fonts::Face> Fonts::parse(Token path, Token data) {
    if (data.empty() || data.contains('\0')) return fail("Invalid bitmap font data");
    Face face;
    Token page;
    int count = -1, pairs = -1;
    if (data.starts_with("\xef\xbb\xbf")) data.remove_prefix(3);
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
                !number(line, "lineHeight", face.lineHeight) || face.lineHeight <= 0 || face.lineHeight > 65535 ||
                !number(line, "pages", pages) || pages != 1 || attribute(line, "packed") == "1")
                return fail("Expected an unpacked one-page BMFont");
        } else if (kind == "page") {
            int id;
            if (!page.empty() || !number(line, "id", id) || id) return fail("Invalid BMFont page");
            page = attribute(line, "file");
            if (page.empty() || page == "." || page == ".." || page.find_first_of("/\\:") != page.npos)
                return fail("Expected a font atlas beside its .fnt file");
        } else if (kind == "chars") {
            if (!number(line, "count", count) || count < 1) return fail("Invalid character count");
        } else if (kind == "char") {
            Glyph g{};
            int id, index;
            if (!number(line, "id", id) || !scalar(id) || !number(line, "page", index) || index ||
                !number(line, "x", g.x) || !number(line, "y", g.y) || g.x < 0 || g.y < 0 ||
                !number(line, "width", g.width) || !number(line, "height", g.height) ||
                g.width < 0 || g.height < 0 || g.x > face.width - g.width || g.y > face.height - g.height ||
                !number(line, "xoffset", g.offsetX) || !number(line, "yoffset", g.offsetY) ||
                !number(line, "xadvance", g.advance) || !face.glyphs.emplace(id, g).second)
                return fail("Invalid or duplicate BMFont glyph");
        } else if (kind == "kernings") {
            if (!number(line, "count", pairs) || pairs < 0) return fail("Invalid kerning count");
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
    face.texture = textures_.emplace(std::string(folder).append(page)).first->c_str();
    return face;
}

Result<const Fonts::Face*> Fonts::get(const ResourceAccess& host, Token path) {
    if (path.empty()) path = "ui/FiraSans.fnt";
    if (!host.readResource || path.contains('\0')) return fail("Invalid UI font resource");
    const auto epoch = host.revision();
    auto it = faces_.find(path);
    if (it == faces_.end()) it = faces_.try_emplace(std::string(path)).first;
    auto& [name, face] = *it;
    if (epoch && face.revision == epoch) return &face;

    struct Request {
        Fonts& fonts;
        Token name;
        Face& face;
        Status status;
    } request{*this, name, face, {}};
    auto receive = [](void* ctx, const char* bytes, std::size_t size, std::uint64_t version) noexcept {
        auto& r = *static_cast<Request*>(ctx);
        if (version && version == r.face.version) return;
        auto result = r.fonts.parse(r.name, bytes ? Token(bytes, size) : Token{});
        if (!result) r.status = std::unexpected(std::move(result).error());
        else {
            r.face = std::move(*result);
            r.face.version = version;
        }
    };
    if (!host.readResource(host.context, name.c_str(), receive, &request))
        return fail("Cannot read UI font " + name);
    if (!request.status) return fail(name + ": " + request.status.error());
    face.revision = epoch;
    return &face;
}

Status Fonts::draw(const ResourceAccess& host, std::vector<OverlayQuad>& output, const OverlayQuad& bounds,
                   Token font, Token text, float size, Token align) {
    if (text.empty()) return {};
    if (!(size > 0) || !std::isfinite(size) || size > 65535 ||
        !std::isfinite(bounds.x + bounds.width) || !std::isfinite(bounds.y + bounds.height))
        return fail("Invalid UI text bounds or font size");
    if (align != "left" && align != "center" && align != "right") return fail("Invalid UI text alignment");
    if (bounds.width <= 0 || bounds.height <= 0) return {};
    auto loaded = get(host, font);
    if (!loaded) return std::unexpected(std::move(loaded).error());
    const Face& face = **loaded;
    const float scale = size / face.em;
    const float advance = face.lineHeight * scale;
    const float lines = 1.f + std::ranges::count(text, '\n');
    float y = bounds.y + (bounds.height - lines * advance) * .5f;
    const auto start = output.size();
    while (!text.empty()) {
        Token line = pop(text, '\n');
        line_.clear();
        float pen = 0;
        std::uint32_t previous = UINT32_MAX;
        while (!line.empty()) {
            std::uint32_t code;
            if (!decode(line, code)) {
                output.resize(start);
                return fail("Invalid UTF-8 in UI text");
            }
            if (code == '\r') continue;
            auto it = face.glyphs.find(code);
            if (it == face.glyphs.end()) it = face.glyphs.find('?');
            if (it == face.glyphs.end()) continue;
            const auto& g = it->second;
            if (auto k = face.kerning.find(pair(previous, it->first)); k != face.kerning.end())
                pen += k->second * scale;
            if (g.width && g.height) line_.push_back({&g, pen});
            pen += g.advance * scale;
            previous = it->first;
        }
        const float x = bounds.x + (bounds.width - pen) * (align == "left" ? 0.f : align == "center" ? .5f : 1.f);
        for (auto letter : line_) {
            const auto& g = *letter.glyph;
            const float gx = x + letter.x + g.offsetX * scale, gy = y + g.offsetY * scale;
            const float left = std::max(gx, bounds.x), top = std::max(gy, bounds.y);
            const float right = std::min(gx + g.width * scale, bounds.x + bounds.width);
            const float bottom = std::min(gy + g.height * scale, bounds.y + bounds.height);
            if (right <= left || bottom <= top) continue;
            auto& q = output.emplace_back(bounds);
            q.texture = face.texture;
            q.x = left;
            q.y = top;
            q.width = right - left;
            q.height = bottom - top;
            q.u = (g.x + (left - gx) / scale) / face.width;
            q.v = (g.y + (top - gy) / scale) / face.height;
            q.du = q.width / scale / face.width;
            q.dv = q.height / scale / face.height;
        }
        y += advance;
    }
    return {};
}

}
