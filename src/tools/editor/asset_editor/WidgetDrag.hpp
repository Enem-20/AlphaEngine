#pragma once
#include "WidgetSource.hpp"

namespace Editor {
class WidgetDrag {
    int x_{}, y_{}, corner_{-1}, index_{-1};
    Box start_{};
    float scale_{1};

  public:
    void cancel() { index_ = -1; }
    bool dragging() const { return index_ >= 0; }
    static Box handle(Box b, int i) { return {b.x + (i & 1 ? b.w : 0) - 4, b.y + (i & 2 ? b.h : 0) - 4, 9, 9}; }
    bool begin(Surface& ui, Box area, int index, float scale, bool corners) {
        int corner = -1;
        if (corners) {
            for (int i = 0; i < 4; ++i)
                if (ui.click(handle(area, i))) corner = i;
            if (corner < 0) return false;
        }
        x_ = int(ui.mouse.x);
        y_ = int(ui.mouse.y);
        corner_ = corner;
        start_ = area;
        scale_ = scale > 0 ? scale : 1;
        index_ = index;
        return true;
    }
    void update(Surface& ui, Box current, const WidgetSource& source, auto done) {
        if (dragging()) {
            int dx = int(ui.mouse.x) - x_, dy = int(ui.mouse.y) - y_;
            current = start_;
            if (corner_ < 0) {
                current.x += dx;
                current.y += dy;
            } else {
                current.w = std::max(1, start_.w + (corner_ & 1 ? dx : -dx));
                current.h = std::max(1, start_.h + (corner_ & 2 ? dy : -dy));
                if (!(corner_ & 1)) current.x += start_.w - current.w;
                if (!(corner_ & 2)) current.y += start_.h - current.h;
            }
            if (ui.mouse.released || !ui.mouse.down) {
                int index = std::exchange(index_, -1);
                if (ui.mouse.released && (dx || dy))
                    done(source.geometry(index, (current.x - start_.x) / scale_,
                                         (current.y - start_.y) / scale_, (current.w - start_.w) / scale_,
                                         (current.h - start_.h) / scale_, start_.w / scale_,
                                         start_.h / scale_));
            }
        }
        ui.outline(current, 0x56ddff);
        for (int i = 0; i < 4; ++i)
            ui.fill(handle(current, i), 0x56ddff);
    }
};
}
