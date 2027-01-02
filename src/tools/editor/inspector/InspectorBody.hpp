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

// The column headers, numbers and hit targets share the same grid.
template<int Columns> requires (Columns == 2 || Columns == 3)
struct TransformGrid {
    static constexpr int pitch = 30, caption = 73, gap = 3;
    int x, top, width;

    static constexpr int height(int rows) { return 20 + rows * pitch; }
    constexpr int y(int row) const { return top + height(row); }
    constexpr Box cell(int row, int axis) const {
        const int step = (width - caption + 1) / Columns;
        return {x + caption + axis * step, y(row), step - gap, 24};
    }
    void axes(Surface& ui) const {
        for (int axis = 0; axis < Columns; ++axis) {
            const auto column = cell(0, axis);
            InspectorAxes::label(ui, {column.x, top, column.w, 18}, axis);
        }
    }
    void label(Surface& ui, int row, std::string_view title) const {
        ui.text({x, y(row), caption - 2, 24}, title, Palette::muted);
    }
    Box angle(Surface& ui, int row) const requires (Columns == 2) {
        // A planar transform rotates around Z. Span both value columns.
        const auto left = cell(row, 0), right = cell(row, 1);
        InspectorAxes::label(ui, {left.x - 17, left.y, 17, left.h}, 2);
        return {left.x, left.y, right.x + right.w - left.x, left.h};
    }
};

struct ObjectTransformLayout {
    int top;
    constexpr int units() const { return top + 30; }
    constexpr int axes2D() const { return top + 27; }
    constexpr int axes3D() const { return axes2D() + TransformGrid<3>::pitch; }
    constexpr int bottom2D(bool sized) const { return axes2D() + TransformGrid<2>::height(sized ? 3 : 2) + 3; }
    constexpr int bottom3D() const { return axes3D() + TransformGrid<3>::height(4) + 3; }
    static constexpr int selectionTop = 218;
    static constexpr int selectionBottom2D = selectionTop + TransformGrid<2>::height(3) + 30 + 12 + 31;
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
