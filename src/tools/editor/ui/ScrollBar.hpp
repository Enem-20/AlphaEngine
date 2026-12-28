#pragma once
#include "Surface.hpp"

namespace Editor {
class ScrollBar {
    int grab_{-1};
    void draw(Surface& ui, Box track, bool upright, int visible, int total, int& offset) {
        const int limit = std::max(0, total - visible);
        offset = std::clamp(offset, 0, limit);
        const int length = upright ? track.h : track.w;
        if (!limit || length < 16) {
            grab_ = -1;
            return;
        }
        const int start = upright ? track.y : track.x;
        const int size = std::max(std::min(20, length - 8), int(double(length) * visible / total));
        const int travel = length - size;
        auto position = [&] { return start + int(double(offset) * travel / limit); };
        const int pointer = int(upright ? ui.mouse.y : ui.mouse.x);
        if (ui.click(track)) {
            const int local = pointer - position();
            grab_ = local >= 0 && local < size ? local : size / 2;
        }
        if (!ui.mouse.down && !ui.mouse.pressed) grab_ = -1;
        // Several rows can share one pixel. A stationary thumb must preserve the exact offset.
        if (grab_ >= 0 && pointer - grab_ != position()) {
            double ratio = std::clamp(double(pointer - grab_ - start) / travel, 0., 1.);
            offset = int(ratio * limit + .5);
        }
        ui.fill(track, Palette::field);
        Box thumb = upright ? Box{track.x + 1, position(), thickness - 2, size}
                            : Box{position(), track.y + 1, size, thickness - 2};
        ui.fill(thumb, grab_ >= 0 || ui.hover(track) ? Palette::muted : Palette::divider);
    }

  public:
    static constexpr int thickness = 10;
    bool dragging() const { return grab_ >= 0; }
    void cancel() { grab_ = -1; }
    void vertical(Surface& ui, Box area, int rows, int total, int& first) {
        draw(ui, {area.x + area.w - thickness, area.y, thickness, area.h}, true, rows, total, first);
    }
    void horizontal(Surface& ui, Box area, int columns, int total, int& left) {
        left += ui.horizontal(area);
        draw(ui, {area.x, area.y + area.h - thickness, area.w, thickness}, false, columns, total, left);
    }
};
}
