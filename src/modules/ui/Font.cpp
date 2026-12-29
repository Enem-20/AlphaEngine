#include "Font.hpp"
#include <algorithm>
#include <cmath>

namespace Alpha::Engine::UI {
using bmfont::Token;
using bmfont::decode;
using bmfont::pair;
using bmfont::pop;

Result<Fonts::Face> Fonts::parse(Token path, Token data) {
    auto font = BitmapFont::parse(path, data);
    if (!font) return fail(std::move(font).error());
    auto texture = textures_.emplace(font->texture).first->c_str();
    return Face{std::move(*font), texture};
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
                   Token font, Token text, float size, Token align, bool wrapText, float cellWidth) {
    if (text.empty()) return {};
    if (!std::isfinite(cellWidth) || cellWidth < 0 || cellWidth > 65535)
        return fail("Invalid UI text cell width");
    if (!(size > 0) || !std::isfinite(size) || size > 65535 ||
        !std::isfinite(bounds.x + bounds.width) || !std::isfinite(bounds.y + bounds.height))
        return fail("Invalid UI text bounds or font size");
    if (align != "left" && align != "center" && align != "right") return fail("Invalid UI text alignment");
    if (bounds.width <= 0 || bounds.height <= 0) return {};
    auto loaded = get(host, font);
    if (!loaded) return std::unexpected(std::move(loaded).error());
    const auto& face = (*loaded)->font;
    const float scale = size / face.em;
    const float advance = face.lineHeight * scale;
    const bool grid = cellWidth > 0;
    const float xMin = grid ? std::round(bounds.x) : bounds.x;
    const float xMax = grid ? std::round(bounds.x + bounds.width) : bounds.x + bounds.width;
    // Wrapping and painting must use identical advances, including for spaces,
    // fallback characters and kerning pairs spanning multi-byte code points.
    struct Pen {
        float width{};
        std::size_t cells{};
        std::uint32_t previous = UINT32_MAX;
    };
    auto place = [&](Pen& pen, std::uint32_t code) -> Letter {
        if (code == '\r') return {};
        auto it = face.glyphs.find(code);
        if (it == face.glyphs.end()) it = face.glyphs.find('?');
        const auto* glyph = it == face.glyphs.end() ? nullptr : &it->second;
        if (grid) {
            const float x = pen.width;
            pen.width = ++pen.cells * cellWidth;
            return {glyph, x};
        }
        if (!glyph) return {};
        if (!face.kerning.empty()) {
            if (auto k = face.kerning.find(pair(pen.previous, it->first)); k != face.kerning.end())
                pen.width += k->second * scale;
        }
        const float x = pen.width;
        pen.width += glyph->advance * scale;
        pen.previous = it->first;
        return {glyph, x};
    };
    auto split = [&](Token line) -> Status {
        do {
            Token remaining = line;
            std::size_t count = 0, separator = 0;
            Pen pen;
            while (!remaining.empty()) {
                std::uint32_t code;
                if (!decode(remaining, code)) return fail("Invalid UTF-8 in UI text");
                place(pen, code);
                if (count && pen.width > bounds.width) break;
                count = line.size() - remaining.size();
                if (code == ' ' || code == '\t') separator = count;
            }
            if (count < line.size() && separator) count = separator;
            wrapped_.push_back(line.substr(0, count));
            line.remove_prefix(count);
        } while (!line.empty());
        return {};
    };
    wrapped_.clear();
    if (wrapText) {
        auto remaining = text;
        do {
            if (auto status = split(pop(remaining, '\n')); !status) {
                wrapped_.clear();
                return status;
            }
        } while (!remaining.empty());
        if (text.ends_with('\n')) wrapped_.emplace_back();
    }
    const float lines = wrapText ? float(wrapped_.size()) : 1.f + std::ranges::count(text, '\n');
    float y = bounds.y + (bounds.height - lines * advance) * .5f;
    const auto start = output.size();
    std::size_t index = 0;
    while (wrapText ? index < wrapped_.size() : !text.empty()) {
        Token line = wrapText ? wrapped_[index++] : pop(text, '\n');
        line_.clear();
        Pen pen;
        while (!line.empty()) {
            std::uint32_t code;
            if (!decode(line, code)) {
                output.resize(start);
                return fail("Invalid UTF-8 in UI text");
            }
            const auto letter = place(pen, code);
            if (letter.glyph && letter.glyph->width && letter.glyph->height) line_.push_back(letter);
        }
        const float x = bounds.x + (bounds.width - pen.width) * (align == "left" ? 0.f : align == "center" ? .5f : 1.f);
        const float baseline = grid ? std::floor(y) : y;
        for (auto letter : line_) {
            const auto& g = *letter.glyph;
            // Round the absolute column position only. Rounding the advance or
            // the start of each coloured run changes spacing further along the line.
            const float column = grid ? std::round(x + letter.x) : x + letter.x;
            const float gx = column + g.offsetX * scale, gy = baseline + g.offsetY * scale;
            const float left = std::max(gx, xMin), top = std::max(gy, bounds.y);
            const float right = std::min(gx + g.width * scale, xMax);
            const float bottom = std::min(gy + g.height * scale, bounds.y + bounds.height);
            if (right <= left || bottom <= top) continue;
            auto& q = output.emplace_back(bounds);
            q.texture = (*loaded)->texture;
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
    wrapped_.clear();
    return {};
}

}
