#pragma once
#include "Surface.hpp"
#include <algorithm>

namespace Editor {
class InspectorRows {
    static constexpr int pitch = 26;
    int top_, capacity_, row_;

  public:
    InspectorRows(const Surface& ui, Box area, int& first, auto total, bool wheel = true)
        : top_(area.y), capacity_(std::max(1, area.h / pitch)) {
        area.h = capacity_ * pitch;
        if (wheel) first = std::max(0, first + ui.scroll(area));
        if (first > 0) first = std::min(first, std::max(0, int(total()) - capacity_));
        row_ = -first;
    }
    int next() {
        const int row = row_++;
        return row >= 0 && row < capacity_ ? top_ + pitch * row : -1;
    }
};
}
