#pragma once

#include "Surface.hpp"

namespace Editor {
struct InspectorAxes {
    static void label(Surface& ui, Box box, int index, std::string_view title = {}) {
        static constexpr std::string_view axes[]{"X", "Y", "Z"};
        static constexpr unsigned colors[]{Palette::axisX, Palette::axisY, Palette::axisZ};
        ui.text(box, title.empty() ? axes[index] : title, colors[index], true);
    }
    static Box field(Surface& ui, Box box, int index, std::string_view title = {}) {
        constexpr int width = 17;
        label(ui, {box.x, box.y, width, box.h}, index, title);
        return {box.x + width, box.y, box.w - width, box.h};
    }
};

class InspectorBody {
    int offset_{};

  public:
    void reset() { offset_ = 0; }
    void draw(Surface& ui, int x, int w, int bottom, auto render, int footer = 26) {
        constexpr int top = 150;
        const int available = ui.height - footer;
        Box area{x - 7, top, w + 14, available - top};
        offset_ = std::clamp(offset_ + ui.scroll(area) * 30, 0, std::max(0, bottom - available));
        if (bottom <= available) render();
        else ui.region(area, area.x, top + offset_, ui.width, ui.height, render);
    }
};
}
