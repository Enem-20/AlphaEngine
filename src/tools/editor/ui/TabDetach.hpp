#pragma once

#include "Surface.hpp"

namespace Editor {
class TabDetach {
    int id_{-1};
    Box panel_{};
    float x_{}, y_{};

  public:
    void begin(const Surface& ui, Box tab, int id, Box panel = {}) {
        const auto& m = ui.mouse;
        if (!m.pressed || !(m.hasEdgePositions ? m.pressInside : m.inside)) return;
        const float x = m.hasEdgePositions ? m.pressX : m.x;
        const float y = m.hasEdgePositions ? m.pressY : m.y;
        if (!tab.contains(x, y)) return;
        id_ = id;
        x_ = x;
        y_ = y;
        panel_ = panel.w > 0 && panel.h > 0 ? panel : Box{0, tab.y, ui.width, tab.h};
    }
    void cancel() { id_ = -1; }
    int update(const Surface& ui) {
        const auto& m = ui.mouse;
        if (id_ < 0) return -1;
        if (ui.gestures.pressed & RightButton) cancel();
        if (!m.released) {
            if (!m.down) cancel();
            return -1;
        }
        const int id = id_;
        cancel();
        // Use the release coordinates even when press, motion and release arrive together.
        const float x = m.hasEdgePositions ? m.releaseX : m.x;
        const float y = m.hasEdgePositions ? m.releaseY : m.y;
        constexpr float threshold = 12;
        if (std::abs(x - x_) < threshold && std::abs(y - y_) < threshold) return -1;
        return panel_.contains(x, y) && Box{0, 0, ui.width, ui.height}.contains(x, y) ? -1 : id;
    }
};
} // namespace Editor
