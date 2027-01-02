#pragma once

#include <Alpha/Engine/PanelLayout.hpp>
#include <Alpha/Engine/UIGroup.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <span>
#if ALPHA_PS1
#include <Alpha/Engine/FixedFont.hpp>
#else
#include <Alpha/Engine/WidgetCanvas.hpp>
#include <memory>
#include <optional>
#endif

namespace Alpha::Engine::UI {
class PanelCanvas {
#if ALPHA_PS1
    FixedFont font_;
    GameFrame* frame_{};
    unsigned short page_{};
    bool ok_{};
#else
    BitmapFont font_;
    std::shared_ptr<WidgetCanvas::GlyphMaterials> glyphs_;
    std::optional<WidgetCanvas> canvas_;
#endif
  public:
    bool load(std::string_view path, std::string_view metrics, std::span<const unsigned char> compact) {
#if ALPHA_PS1
        return font_.load(compact);
#else
        auto font = BitmapFont::parse(path, metrics);
        if (!font) return false;
        font_ = std::move(*font);
        glyphs_ = std::make_shared<WidgetCanvas::GlyphMaterials>();
        if (canvas_) canvas_.reset();
        return true;
#endif
    }
    bool begin(GameFrame& frame, WidgetArea area) {
#if ALPHA_PS1
        auto page = frame.bind(font_.texture());
        if (!page) return false;
        page_ = *page;
        frame_ = &frame;
        ok_ = true;
#else
        canvas_.emplace(frame, area, font_);
        // A frame can outlive this panel or its font. Rehashing the map
        // preserves the material addresses recorded by previous frames.
        canvas_->glyphs_ = glyphs_.get();
        frame.retain(glyphs_);
#endif
        return true;
    }
    bool ok() const {
#if ALPHA_PS1
        return ok_;
#else
        return canvas_->ok;
#endif
    }
    int width(std::string_view value, int size) const {
#if ALPHA_PS1
        return font_.width(value);
#else
        return canvas_->width(value, size);
#endif
    }
    void box(WidgetArea r, unsigned color, unsigned opacity = 255) {
        if (r.w < 1 || r.h < 1 || !opacity) return;
#if ALPHA_PS1
        ok_ &= frame_->fill(r.x, r.y, r.w, r.h, color);
#else
        if (opacity == 255) canvas_->box(r, color);
        else canvas_->alpha(r, color, float(opacity) / 255);
#endif
    }
    WidgetArea group(WidgetArea r, const Group& style, float scale = 1) {
        auto layout = decoration::Frame::layout({r.x, r.y, r.w, r.h}, style, style.title[0], scale);
        layout.draw(style, [&](Pixels part, unsigned color) {
            box({part.x, part.y, part.width, part.height}, color >> 8, color & 255);
            return ok();
        });
        auto c = layout.caption;
        if (!c.empty() && (style.titleColor & 255))
            label({c.x, c.y, c.width, c.height}, style.title, std::max(1, decoration::pixels(style.titleSize, scale, 256)), style.titleColor >> 8);
        auto b = layout.content;
        return {b.x, b.y, b.width, b.height};
    }
    void separator(WidgetArea r, const Separator& style = {}, float scale = 1) {
        auto line = decoration::line({r.x, r.y, r.w, r.h}, style, scale);
        box({line.x, line.y, line.width, line.height}, style.color >> 8, style.color & 255);
    }
    void label(WidgetArea r, std::string_view value, int size, unsigned color, int align = 1, bool strong = false) {
        if (r.w < 1 || r.h < 1 || value.empty()) return;
#if ALPHA_PS1
        int gap = align == 1 ? 0 : std::max(0, r.w - font_.width(value));
        int x = r.x + (align == 2 ? gap / 2 : gap);
        ok_ &= font_.print(*frame_, page_, x, r.y + (r.h % 12) / 2, r.w, std::max(1, r.h / 12), value, color);
#else
        WidgetSpec style;
        style.fontSize = size;
        style.minFontSize = std::max(1, size * 2 / 3);
        style.align = align;
        style.vertical = 512;
        style.color = (color << 8) | 255;
        canvas_->label(r, style, value, 1);
        if (strong) {
            ++r.x;
            canvas_->label(r, style, value, 1);
        }
#endif
    }
};

template<class Key, unsigned Capacity>
class PanelCache {
#if ALPHA_PS1
    DrawCommand commands_[Capacity]{};
    unsigned count_{};
    Key last_{};
#endif
  public:
    bool draw(GameFrame& frame, const Key& key, auto&& render, bool cacheable = true) {
#if ALPHA_PS1
        if (!cacheable) { count_ = 0; return render(); }
        if (count_ && last_ == key) return frame.replay({commands_, count_});
        count_ = 0;
        unsigned first = frame.frame().count;
        if (!render()) return false;
        auto view = frame.frame();
        if (view.count - first <= Capacity) {
            count_ = view.count - first;
            last_ = key;
            for (unsigned i = 0; i < count_; ++i)
                Alpha::Engine::detail::copyCommand(commands_[i], view.commands[first + i]);
        }
        return true;
#else
        return render();
#endif
    }
};
}
