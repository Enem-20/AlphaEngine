#pragma once

#include "ScrollBar.hpp"

namespace Editor {

// Keep the document and its scroll offsets together when its dock changes size.
class DockViewport {
    static constexpr int minWidth = 1024, minHeight = 600;
    ScrollBar horizontal_, vertical_;
    int left_{}, top_{};
    std::uint8_t held_{};
    bool dragging_{};

    Box layout(Surface& ui, Box area) {
        constexpr int bar = ScrollBar::thickness;
        const bool wide = area.w < minWidth || (area.h < minHeight && area.w - bar < minWidth);
        const bool tall = area.h < minHeight || (wide && area.h - bar < minHeight);
        const Box body{area.x, area.y, area.w - (tall ? bar : 0), area.h - (wide ? bar : 0)};
        if (wide && tall) ui.fill({area.x + body.w, area.y + body.h, bar, bar}, Palette::field);
        if (wide) {
            const Box track{area.x, area.y + body.h, body.w, bar};
            const int steps = ui.horizontal(track);
            // ScrollBar::horizontal already adds one column per step.
            left_ += steps ? steps * 15 : ui.scroll(track) * 16;
            horizontal_.horizontal(ui, track, body.w, minWidth, left_);
        } else {
            horizontal_.cancel();
            left_ = 0;
        }
        if (tall) {
            const Box track{area.x + body.w, area.y, bar, body.h};
            top_ += ui.scroll(track) * 16;
            vertical_.vertical(ui, track, body.h, minHeight, top_);
        } else {
            vertical_.cancel();
            top_ = 0;
        }
        return body;
    }

    void input(Surface& ui, Box area) {
        auto& mouse = ui.mouse;
        auto& g = ui.gestures;
        if (horizontal_.dragging() || vertical_.dragging()) {
            mouse = {};
            g = {};
        }
        mouse.drawableWidth = ui.width;
        mouse.drawableHeight = ui.height;
        const Box visible{left_, top_, area.w, area.h};
        if (mouse.hasEdgePositions) {
            mouse.pressInside &= visible.contains(mouse.pressX, mouse.pressY);
            mouse.releaseInside &= visible.contains(mouse.releaseX, mouse.releaseY);
            mouse.pressed &= mouse.pressInside;
        }
        dragging_ |= mouse.pressed;
        mouse.down &= dragging_;
        mouse.released &= dragging_;
        if (!mouse.down) dragging_ = false;
        const int dx = area.x - left_, dy = area.y - top_;
        if (!area.contains(g.pressX, g.pressY)) {
            g.pressed = 0;
            g.twice = g.thrice = false;
        }
        g.pressX -= dx;
        g.pressY -= dy;
        held_ = (held_ | g.pressed) & g.held;
        g.held = held_;
        if (!mouse.inside && !held_) g.relativeX = g.relativeY = 0;
        std::erase_if(g.files, [&](const auto& drop) { return !area.contains(drop.x, drop.y); });
        for (auto& drop : g.files) {
            drop.x -= dx;
            drop.y -= dy;
        }
    }

    // Preserve the page and its original atlas rectangle. Partial crops can
    // start beyond texel 255, which cannot be represented by DrawCommand::u/v.
    static void crop(float& offset, float& scale, int start, int extent,
                     int visible, int length, unsigned texel, unsigned span, unsigned size) {
        const float fraction = float(length) / extent;
        offset += scale * (texel * (1.f - fraction) + span * (float(visible - start) / extent)) / size;
        scale *= fraction;
    }
    static bool project(GameFrame& frame, DrawCommand& cmd, Box origin, Box clip) {
        if (cmd.layer == DrawCommand::Layer::Window) return true;
        auto& p = cmd.points;
        if (p[0].x != p[3].x || p[0].y != p[1].y || p[1].x != p[2].x || p[2].y != p[3].y) {
            for (auto& vertex : p) {
                const int x = vertex.x + origin.x, y = vertex.y + origin.y;
                if (x < clip.x || y < clip.y || x > clip.x + clip.w || y > clip.y + clip.h) return false;
                vertex = {short(x), short(y)};
            }
            return true;
        }
        const int x = p[0].x + origin.x, y = p[0].y + origin.y;
        const int w = p[2].x - p[0].x, h = p[2].y - p[0].y;
        const int left = std::max(x, clip.x), top = std::max(y, clip.y);
        const int right = std::min(x + w, clip.x + clip.w), bottom = std::min(y + h, clip.y + clip.h);
        if (left >= right || top >= bottom) return false;
        if ((cmd.textured() || cmd.surface.material) &&
            (x != left || y != top || x + w != right || y + h != bottom)) {
            Material style = cmd.surface.material ? *cmd.surface.material : Material{};
            const auto* page = cmd.textured() ? frame.texture(cmd.surface.page) : nullptr;
            if (cmd.textured() && (!page || !page->width || !page->height)) return false;
            crop(style.offsetU, style.scaleU, x, w, left, right - left,
                 page ? cmd.u : 0, page ? cmd.w : 1, page ? page->width : 1);
            crop(style.offsetV, style.scaleV, y, h, top, bottom - top,
                 page ? cmd.v : 0, page ? cmd.h : 1, page ? page->height : 1);
            cmd.surface.material = frame.style(std::move(style));
        }
        p[0] = {short(left), short(top)};
        p[1] = {short(right), short(top)};
        p[2] = {short(right), short(bottom)};
        p[3] = {short(left), short(bottom)};
        return true;
    }

  public:
    void draw(Surface& ui, Box area, GameFrame& frame, auto&& render) {
        if (area.w <= ScrollBar::thickness || area.h <= ScrollBar::thickness) return;
        const auto body = layout(ui, area);
        const auto clip = ui.visible(body);
        const Box content{left_, top_, std::max(body.w, minWidth), std::max(body.h, minHeight)};
        const auto origin = ui.absolute({body.x - left_, body.y - top_, 0, 0});
        ui.viewport(body, content, [&] {
            input(ui, body);
            // This background must precede the preview. Retained UI would cover it.
            if (!frame.fill(clip.x, clip.y, clip.w, clip.h, ui.color(Palette::background))) return;
            const auto first = frame.commandCount();
            render();
            // The outer Surface applies the display scale exactly once at finish().
            frame.filterFrom(first, [&](auto& command) { return project(frame, command, origin, clip); });
        });
    }
};
}
