#pragma once

#include "ScrollBar.hpp"
#include <Alpha/Engine/FrameCapture.hpp>

namespace Editor {
class FrameDebugger {
    using Kind = FrameCapture::Kind;
    FrameCapture capture_;
    ScrollBar calls_, details_;
    int first_{}, detail_{};
    bool open_{}, drawn_{}, requested_{}, missing_{}, follow_{};

    static std::string_view label(Kind kind) {
        switch (kind) {
        case Kind::Sprites: return "Sprites";
        case Kind::Triangles: return "Triangles";
        case Kind::Mesh: return "Mesh";
        case Kind::Fullscreen: return "Fullscreen";
        case Kind::Compute: return "Compute";
        }
        return {};
    }
    static std::string_view blend(MaterialBlend value) {
        switch (value) {
        case MaterialBlend::Alpha: return "Alpha";
        case MaterialBlend::Additive: return "Additive";
        case MaterialBlend::Opaque: return "Opaque";
        case MaterialBlend::Premultiplied: return "Premultiplied";
        case MaterialBlend::Multiply: return "Multiply";
        case MaterialBlend::Screen: return "Screen";
        }
        return {};
    }
    void reset() {
        capture_.clear();
        calls_ = details_ = {};
        first_ = detail_ = 0;
        requested_ = follow_ = missing_ = false;
    }
    void select(std::size_t count) {
        capture_.show(count);
        follow_ = true;
        detail_ = 0;
    }
    void properties(Surface& ui, Box box, const FrameCapture::Draw& draw) {
        const int rows = box.h / 19;
        const bool geometry = draw.kind != Kind::Fullscreen && draw.kind != Kind::Compute;
        const int count = 3 + int(draw.textures.size()) + (geometry ? 2 : 0);
        detail_ += ui.scroll(box);
        details_.vertical(ui, box, rows, count, detail_);
        int at = -detail_;
        auto line = [&](std::string_view text, unsigned color = Palette::text) {
            int y = at++;
            if (y >= 0 && y < rows) ui.text({box.x + 7, box.y + 19 * y, box.w - 19, 19}, text, color);
        };
        line(draw.pass + "  >  " + draw.target, Palette::heading);
        if (geometry)
            line(std::to_string(draw.instances) + " instances   " + std::to_string(draw.triangles) + " tris", Palette::secondary);
        line("Shader   " + draw.shader + (draw.indexedTextures() ? " (bindless)" : ""));
        for (const auto& image : draw.textures) {
            auto text = image.slot == UINT32_MAX ? "Tex   " + image.name :
                "[" + std::to_string(image.slot) + "] " +
                (image.filter == MaterialFilter::Linear ? "Linear   " : "Nearest   ") + image.name;
            if (image.width) text += "   " + std::to_string(image.width) + "x" + std::to_string(image.height);
            line(text);
        }
        if (geometry) {
            line(std::string(blend(draw.blend)) + (draw.indexedTextures() ? "   Per-texture filtering" :
                 draw.filter == MaterialFilter::Linear ? "   Linear" : "   Nearest"),
                 Palette::secondary);
            line(draw.state.wireframe ? "Wireframe" : "Solid", Palette::secondary);
        } else line(label(draw.kind), Palette::secondary);
    }
    bool controls(Surface& ui, Box bar, bool playing) {
        if (bar.w <= 0 || bar.h <= 0) return true;
        const auto* shot = capture_.snapshot();
        int x = bar.x, end = bar.x + bar.w;
        if (shot) {
            const int width = std::min(bar.w, 62);
            if (ui.button({end - width, bar.y, width, bar.h}, "Release")) {
                reset();
                return false;
            }
            end -= width + 4;
        }
        auto button = [&](int width, std::string_view title, bool selected = false, bool enabled = true) {
            const Box box{x, bar.y, width, bar.h};
            x += width + 3;
            return ui.button(box, title, selected, enabled);
        };
        if ((!shot || end - x >= 172) &&
            button(std::min(bar.w, 77), shot ? "Recapture" : "Capture", false, playing)) {
            reset();
            capture_.request();
            requested_ = true;
            return false;
        }
        if (!shot) return true;
        const auto count = shot->draws.size();
        const auto current = capture_.visible();
        if (end - x >= 53) {
            if (button(25, "<", false, current > 0)) select(current - 1);
            if (button(25, ">", false, current < count)) select(current + 1);
        }
        if (end - x >= 36 && button(36, "All", current == count)) select(count);
        if (end - x >= 60)
            ui.text({x, bar.y, end - x, bar.h}, std::to_string(capture_.visible()) + " / " + std::to_string(count) +
                    (end - x >= 185 ? "    " + std::string(backendName(shot->backend)) : ""), Palette::heading);
        return true;
    }
    void content(Surface& ui, Window* window, bool playing) {
        const auto* shot = capture_.snapshot();
        if (!shot) {
            ui.text({10, 0, ui.width - 20, ui.height},
                    !playing ? "Start Play to inspect a frame." :
                    missing_ ? "No frame submitted. Check the active renderer." :
                    "Capture pauses Play on the next submitted frame.",
                    missing_ ? Palette::warning : Palette::secondary, true);
            return;
        }
        const int count = int(shot->draws.size());
        const int rows = ui.height / 20;
        const int width = ui.width * 44 / 100;
        const Box list{0, 0, width, ui.height};
        auto key = [&](Key value) { return window && ui.hover(list) && window->isKeyPressed(value); };
        const int current = int(capture_.visible());
        if (key(Key::Left) || key(Key::Up)) select(std::max(0, current - 1));
        if (key(Key::Right) || key(Key::Down)) select(current + 1);
        if (key(Key::Home)) select(0);
        if (key(Key::End)) select(count);
        if (rows <= 0) return;
        ui.fill(list, Palette::inset);
        if (follow_) {
            const int selected = int(capture_.visible());
            first_ = std::clamp(first_, selected - rows + 1, selected);
            follow_ = false;
        }
        first_ += ui.scroll(list);
        calls_.vertical(ui, list, rows, count + 1, first_);
        for (int i = first_; i <= count && i < first_ + rows; ++i) {
            Box row{list.x, list.y + (i - first_) * 20, list.w - ScrollBar::thickness, 20};
            if (ui.click(row)) select(i);
            if (i == int(capture_.visible())) ui.fill(row, Palette::selection);
            else if (ui.hover(row)) ui.fill(row, Palette::hover);
            auto text = std::to_string(i) + "   ";
            if (i) {
                const auto& draw = shot->draws[i - 1];
                text += label(draw.kind);
                if (draw.instances > 1) text += " x" + std::to_string(draw.instances);
                text += "   " + draw.pass;
            } else text += "Clear";
            ui.text({row.x + 6, row.y, row.w - 8, row.h}, text, Palette::text);
        }
        const Box panel{width, list.y, ui.width - width, list.h};
        if (auto i = capture_.visible()) properties(ui, panel, shot->draws[i - 1]);
        else ui.text(panel, count ? "Frame clear" : "No draw calls", Palette::secondary, true);
    }

public:
    void open() { open_ = true; }
    bool active() const { return open_; }
    bool displayed() const { return drawn_; }
    void close() {
        reset();
        drawn_ = open_ = false;
    }
    void draw(Surface& ui, Box toolbar, Box area, Window* window, bool playing) {
        if (!playing) reset();
        drawn_ = open_ = true;
        if (!controls(ui, toolbar, playing)) return;
        ui.region(area, 0, 0, area.w, area.h, [&] { content(ui, window, playing); });
    }
    [[nodiscard]] FrameCapture::Scope frame(Runtime& runtime, bool playing, bool paused = true) {
        if (!std::exchange(drawn_, false) || !playing || (!paused && !requested_)) {
            if (capture_.snapshot() || capture_.pending()) reset();
            return {nullptr, capture_};
        }
        if (!capture_.snapshot() && !capture_.pending()) return {nullptr, capture_};
        return capture_.attach(runtime.draw());
    }
    bool captured() {
        if (!std::exchange(requested_, false)) return false;
        if (capture_.snapshot()) {
            follow_ = true;
            return true;
        }
        capture_.clear();
        missing_ = true;
        return false;
    }
};
}
