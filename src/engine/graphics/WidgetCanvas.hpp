#pragma once

#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/WidgetLayout.hpp>
#if ALPHA_PLAY_MODULE
#include <Alpha/Engine/PanelLayout.hpp>
#endif
#include <Alpha/Engine/BitmapFont.hpp>
#include <array>
#include <algorithm>
#include <cmath>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Alpha::Engine::UI {
class WidgetCanvas {
    friend class PanelCanvas;
    using Region = WidgetArea;
    using Material = Alpha::Engine::Material;
    using GlyphMaterials = std::unordered_map<unsigned, Material>;
    Alpha::Engine::GameFrame& frame_;
    const BitmapFont& font_;
    Material ink_;
    GlyphMaterials* glyphs_{};
#if ALPHA_PLAY_MODULE
    struct Trace {
        GameFrame& frame;
        unsigned id, first{frame.frame().count};
        ~Trace() { PanelTrace::paint(id, first, frame.frame().count); }
    };
#endif
    struct Line {
        std::string_view text;
        int width;
    };
    std::vector<Line> lines_;

    const BitmapFont::Glyph& next(std::string_view& str, unsigned& previous, float& pen, unsigned& c) const {
        if (!bmfont::decode(str, c))
            c = '?';
        auto found = font_.glyphs.find(c == 0xa0 ? ' ' : c);
        if (found == font_.glyphs.end())
            found = font_.glyphs.find('?');
        if (found == font_.glyphs.end()) {
            static const BitmapFont::Glyph empty{};
            return empty;
        }
        if (!font_.kerning.empty()) {
            auto k = font_.kerning.find(bmfont::pair(previous, found->first));
            if (k != font_.kerning.end())
                pen += k->second;
        }
        previous = found->first;
        return found->second;
    }
    float measure(std::string_view str, int size, auto visit) const {
        float pen = 0;
        unsigned previous = UINT32_MAX, c{};
        while (!str.empty()) {
            const auto& glyph = next(str, previous, pen, c);
            visit(glyph, pen, previous);
            pen += glyph.advance;
        }
        return pen * size / std::max(1, font_.em);
    }

  public:
    Region area;
#if ALPHA_EDITOR || ALPHA_PLAY_MODULE
    static constexpr Region commandBounds{-32767, -32767, 65534, 65534};
#endif
    bool ok{true};
    WidgetCanvas(GameFrame& frame, Region bounds, const BitmapFont& font)
        : frame_(frame), font_(font), area(bounds) {}

    void box(Region r, unsigned rgb, const Material* source = nullptr, float u = 0, float v = 0, float du = 1,
             float dv = 1) {
        submit(r, rgb, source, u, v, du, dv, false);
    }

    void sprite(Region r, unsigned rgb, const Material* material, float u = 0, float v = 0, float du = 1,
                float dv = 1) {
        submit(r, rgb, material, u, v, du, dv, true);
    }

  private:
    void submit(Region r, unsigned rgb, const Material* source, float u, float v, float du, float dv,
                bool persistent) {
#if ALPHA_PLAY_MODULE
        Trace trace{frame_, r.trace};
#endif
        auto clip = area;
#if ALPHA_PLAY_MODULE
        if (PanelTrace::isolated()) clip = commandBounds;
#endif
        int x = std::max(r.x, clip.x), y = std::max(r.y, clip.y);
        int w = std::min(r.x + r.w, clip.x + clip.w) - x;
        int h = std::min(r.y + r.h, clip.y + clip.h) - y;
        if (w <= 0 || h <= 0)
            return;
        if (source && (!persistent || u || v || du != 1 || dv != 1 || w != r.w || h != r.h)) {
            Material style = *source;
            style.offsetU += (u + du * (x - r.x) / r.w) * style.scaleU;
            style.offsetV += (v + dv * (y - r.y) / r.h) * style.scaleV;
            style.scaleU *= du * w / r.w;
            style.scaleV *= dv * h / r.h;
            source = frame_.style(std::move(style));
        }
        ok &= frame_.fill(x, y, w, h, rgb, {.material = source});
    }

  public:
    void alpha(Region r, unsigned rgb, float opacity, bool additive = false) {
        Material m;
        m.a = std::clamp(opacity, 0.f, 1.f);
        m.blend = additive ? "additive" : "alpha";
        sprite(r, rgb, frame_.style(std::move(m)));
    }

    int width(std::string_view str, int size) const {
        return int(std::lround(measure(str, size, [](const auto&, float, unsigned) {})));
    }

    void wrap(std::string_view s, int size, int maxWidth) {
        lines_.clear();
        while (!s.empty()) {
            auto tail = s;
            size_t count = 0, space = 0;
            float sum = 0, beforeSpace = 0;
            unsigned previous = UINT32_MAX, c{};
            while (!tail.empty()) {
                // next() also applies kerning. A rejected character must
                // not contribute either its advance or its kerning pair.
                const float before = sum;
                auto& glyph = next(tail, previous, sum, c);
                if (c == '\n') {
                    sum = before;
                    break;
                }
                if (c == ' ') {
                    space = count;
                    beforeSpace = before;
                }
                sum += glyph.advance;
                if (sum * size > float(maxWidth) * font_.em && count) {
                    sum = space ? beforeSpace : before;
                    if (space) count = space;
                    break;
                }
                count = s.size() - tail.size();
            }
            lines_.push_back({s.substr(0, count), int(std::lround(sum * size / std::max(1, font_.em)))});
            s.remove_prefix(count);
            while (!s.empty() && s.front() == ' ')
                s.remove_prefix(1);
            if (!s.empty() && s.front() == '\n')
                s.remove_prefix(1);
        }
    }

    void text(int x, int y, std::string_view str, int size, unsigned rgb, float opacity = 1) {
        if (font_.em <= 0 || font_.width <= 0 || font_.height <= 0) {
            ok = false;
            return;
        }
        auto prepare = [&](Material& ink) {
            ink.texture = font_.texture;
            ink.filter = "linear";
            ink.blend = "alpha";
        };
        const bool reuse = glyphs_ && opacity == 1;
        ink_.a = opacity;
        auto scale = [&](float n) { return int(std::lround(n * size / font_.em)); };
        measure(str, size, [&](const auto& g, float pen, unsigned code) {
            if (!g.width || !g.height) return;
            const Region r{x + scale(pen + g.offsetX), y + scale(g.offsetY), scale(g.width), scale(g.height)};
            if (!reuse || r.x < area.x || r.y < area.y ||
                r.x + r.w > area.x + area.w || r.y + r.h > area.y + area.h) {
                if (ink_.texture.empty()) prepare(ink_);
                box(r, rgb, &ink_, float(g.x) / font_.width, float(g.y) / font_.height,
                    float(g.width) / font_.width, float(g.height) / font_.height);
                return;
            }
            // Geometry and tint belong to the command. Only clipped glyphs
            // need a frame-local copy of the font's immutable UV transform.
            auto [it, added] = glyphs_->try_emplace(code);
            auto& ink = it->second;
            if (added) {
                prepare(ink);
                ink.offsetU = float(g.x) / font_.width;
                ink.offsetV = float(g.y) / font_.height;
                ink.scaleU = float(g.width) / font_.width;
                ink.scaleV = float(g.height) / font_.height;
            }
            sprite(r, rgb, &ink);
        });
    }

    static unsigned blend(unsigned a, unsigned b, float t) {
        unsigned out = 0;
        for (int i : {0, 8, 16, 24})
            out |= unsigned(std::lround((1 - t) * ((a >> i) & 255) + t * ((b >> i) & 255))) << i;
        return out;
    }

    static unsigned layerBase(unsigned rgb, const WidgetSpec& spec) {
        if (!spec.visible || spec.anchorMin != WidgetSpec::Pair{} || spec.anchorMax != WidgetSpec::Pair{1, 1} ||
            spec.position != WidgetSpec::Pair{} || spec.sizeDelta != WidgetSpec::Pair{})
            return rgb;
        unsigned fill = spec.sprite.empty() ? 0xffffffff : spec.spriteFill;
        float alpha = float((fill & 255) * (spec.color & 255)) / (255 * 255);
        if (alpha <= 0 || alpha >= 1)
            return rgb;
        auto linear = [](float c) {
            return c <= .04045f ? c / 12.92f : std::pow((c + .055f) / 1.055f, 2.4f);
        };
        unsigned result{};
        for (int i : {0, 8, 16}) {
            float base = ((rgb >> i) & 255) / 255.f;
            float tint = ((spec.color >> (8 + i)) & 255) / 255.f;
            float front = ((fill >> (8 + i)) & 255) * tint / 255.f;
            float c = std::lerp(linear(base), linear(front), alpha);
            float mixed = c <= .0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.f / 2.4f) - .055f;
            float adjusted = (mixed - alpha * front) / (1 - alpha);
            result |= unsigned(std::lround(255 * std::clamp(adjusted, 0.f, 1.f))) << i;
        }
        return result;
    }

    void background(Region b, const WidgetSpec& spec, float scale, unsigned state = 0xffffffff) {
        background(b, spec, scale, state, spec.color);
    }
    void background(Region b, const WidgetSpec& spec, float scale, unsigned state, unsigned tint) {
#if ALPHA_PLAY_MODULE
        Trace trace{frame_, b.trace};
#endif
        if (!spec.visible || b.w <= 0 || b.h <= 0)
            return;
        unsigned rgba = 0;
        for (int i : {0, 8, 16, 24})
            rgba |= ((((state >> i) & 255) * ((tint >> i) & 255) + 127) / 255) << i;
        if (spec.sprite.empty()) {
            alpha(b, rgba >> 8, (rgba & 255) / 255.f);
            return;
        }
        Alpha::Engine::Material m;
        m.texture = spec.sprite;
        m.blend = "alpha";
        m.filter = "linear";
        m.a = (rgba & 255) / 255.f;
        auto& k = spec.border;
        auto edge = [&](float n, int size) { return std::clamp(int(std::round(n * scale)), 0, size / 2); };
        int xs[]{b.x, b.x + edge(k[0], b.w), b.x + b.w - edge(k[2], b.w), b.x + b.w};
        int ys[]{b.y, b.y + edge(k[1], b.h), b.y + b.h - edge(k[3], b.h), b.y + b.h};
        float u[]{0, k[0] / spec.spriteSize[0], 1 - k[2] / spec.spriteSize[0], 1},
            v[]{0, k[1] / spec.spriteSize[1], 1 - k[3] / spec.spriteSize[1], 1};
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 3; ++x)
                box({xs[x], ys[y], xs[x + 1] - xs[x], ys[y + 1] - ys[y]}, rgba >> 8, &m, u[x], v[y],
                    u[x + 1] - u[x], v[y + 1] - v[y]);
    }

    void label(Region b, const WidgetSpec& spec, std::string_view value, float scale) {
        label(b, spec, value, scale, spec.color, spec.fontSize);
    }
    void label(Region b, const WidgetSpec& spec, std::string_view value, float scale, unsigned color, float fontSize) {
#if ALPHA_PLAY_MODULE
        Trace trace{frame_, b.trace};
#endif
        if (!spec.visible || !(color & 255) || b.w < 1 || b.h < 1)
            return;
        int size = std::max(1, int(std::round(std::clamp(fontSize, 1.f, 512.f) * scale)));
        const auto limit = spec.wrapText ? b.w : 0x3fffffff;
        bool wrapped = false;
        if (spec.minFontSize > 0) {
            int lo = std::max(1, int(std::round(spec.minFontSize * scale))), hi = size;
            auto fits = [&](int candidate) {
                wrap(value, candidate, limit);
                return int(lines_.size()) * int(std::round(candidate * 1.15f)) <= b.h &&
                       std::ranges::all_of(lines_, [&](const Line& line) { return line.width <= b.w; });
            };
            // Most captions fit without shrinking. Reuse that layout directly.
            if (lo < hi && fits(hi)) wrapped = true;
            else {
                --hi;
                while (lo < hi) {
                    const int mid = (lo + hi + 1) / 2;
                    if (fits(mid)) lo = mid;
                    else hi = mid - 1;
                }
                size = lo;
            }
        }
        if (!wrapped) wrap(value, size, limit);
        int step = int(std::round(size * 1.15f));
        int extra = b.h - int(lines_.size()) * step;
        int y = b.y + (spec.vertical == 512 ? (extra + (extra > 0)) / 2 : spec.vertical == 1024 ? extra : 0);
        for (const auto& line : lines_) {
            int space = b.w - line.width;
            int x = b.x + (spec.align == 2 ? space / 2 : spec.align == 4 ? space : 0);
            text(x, y, line.text, size, color >> 8, (color & 255) / 255.f);
            y += step;
        }
    }

    bool decorate(Region rect, const WidgetSpec& spec, float scale) {
        const Pixels bounds{rect.x, rect.y, rect.w, rect.h};
        auto paint = [&](Pixels r, unsigned color) {
            if (r.empty() || !(color & 255)) return true;
            Region part{r.x, r.y, r.width, r.height};
            if ((color & 255) == 255) box(part, color >> 8);
            else alpha(part, color >> 8, (color & 255) / 255.f);
            return ok;
        };
        if (auto* group = spec.group.get()) {
            auto frame = decoration::Frame::layout(bounds, *group, group->title[0], scale);
            if (!frame.draw(*group, paint) || frame.caption.empty()) return true;
            const auto r = frame.caption;
            WidgetSpec style;
            style.fontSize = group->titleSize;
            style.color = group->titleColor;
            style.vertical = 512;
            style.wrapText = false;
            const auto saved = area;
            const auto clip = r.intersect({area.x, area.y, area.w, area.h});
            area = {clip.x, clip.y, clip.width, clip.height};
            label({r.x, r.y, r.width, r.height}, style, group->title, scale);
            area = saved;
            return true;
        }
        if (!spec.separator) return false;
        paint(decoration::line(bounds, *spec.separator, scale), spec.separator->color);
        return true;
    }

    void widget(const WidgetSpec& spec, Region rect, float scale, unsigned tint = 0xffffffff) {
        if (!spec.visible || decorate(rect, spec, scale)) return;
        if (!spec.sprite.empty() || spec.themedButton || (spec.text.empty() && spec.color != 0xffffffff))
            background(rect, spec, scale, tint);
        if (!spec.text.empty()) label(rect, spec, spec.text, scale);
    }

    void draw(const WidgetLayout& layout, float scale = 1) {
        scale = layout.scale(scale);
        const auto saved = area;
        layout.visit(area, scale, [&](const WidgetSpec& spec, Region rect, Pixels clip) {
            area = {clip.x, clip.y, clip.width, clip.height};
            widget(spec, rect, scale, spec.themedButton ? spec.normal : 0xffffffff);
        });
        area = saved;
    }
};
}
