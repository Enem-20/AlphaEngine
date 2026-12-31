#pragma once
#include "EditorProject.hpp"

#include "Surface.hpp"
#include <algorithm>
#include <Alpha/Contracts/IO.hpp>

namespace Editor {
class PanelLayout {
    enum class Edge { None, Left, Right, Bottom };
    Edge drag_{}, hover_{};
    int grab_{}, side_{}, footer_{166}, inspector_[3]{};
    Alpha::Engine::WindowId cursorWindow_{};
    Alpha::Engine::CursorShape cursor_ = Alpha::Engine::CursorShape::Arrow;
    bool cursorSet_{};
    const std::filesystem::path path = Editor::project.build / "editor.layout";

    Edge hit(const Surface& ui) const {
        if (ui.hover({right - 4, 40, 8, ui.height - 63}))
            return Edge::Right;
        if (ui.hover({0, bottom - 4, right, 8}))
            return Edge::Bottom;
        if (ui.hover({left - 4, 40, 8, ui.height - 63}))
            return Edge::Left;
        return Edge::None;
    }
  public:
    int left{}, right{}, bottom{};
    void configure(int side, int inspector, int footer) {
        if (side > 0)
            side_ = side;
        if (inspector > 0)
            inspector_[0] = inspector;
        if (footer > 0)
            footer_ = footer;
    }
    bool resizing() const { return drag_ != Edge::None; }
    explicit PanelLayout(bool restore = true) {
        if (!restore)
            return;
        Alpha::IO::InputFile input(path);
        if (!(input >> side_ >> footer_ >> inspector_[0] >> inspector_[1] >> inspector_[2])) {
            side_ = 0;
            footer_ = 166;
            std::fill_n(inspector_, 3, 0);
        }
    }
    void update(Surface& ui, bool script, bool wide, bool save) {
        int& preferred = inspector_[script ? (wide ? 2 : 1) : 0];
        const int w = ui.width, h = ui.height;
        const int minLeft = std::min(204, w / 3);
        const int minRight = std::min(script ? 260 : 235, w / 3);
        const int center = std::min(290, w - minLeft - minRight);
        const int top = std::min(236, h * 2 / 3);
        const int lower = std::min(132, h - top);
        auto bounds = [&] {
            left = std::clamp(side_ ? side_ : std::clamp(w / 5, 250, 270), minLeft, w - center - minRight);
            int width = script ? w * (wide ? 62 : 40) / 100 : std::min(300, w / 4);
            right = w - std::clamp(preferred ? preferred : width, minRight, w - left - center);
            bottom = h - std::clamp(footer_, lower, h - top);
        };
        bounds();
        hover_ = hit(ui);
        auto& m = ui.mouse;
        if (drag_ == Edge::None && m.pressed && hover_ != Edge::None) {
            drag_ = hover_;
            grab_ =
                drag_ == Edge::Bottom ? int(m.y) - bottom : int(m.x) - (drag_ == Edge::Left ? left : right);
        }
        if (drag_ != Edge::None) {
            if (drag_ == Edge::Left)
                side_ = std::clamp(int(m.x) - grab_, minLeft, right - center);
            if (drag_ == Edge::Right)
                preferred = std::clamp(w - int(m.x) + grab_, minRight, w - left - center);
            if (drag_ == Edge::Bottom)
                footer_ = std::clamp(h - int(m.y) + grab_, lower, h - top);
            bounds();
            hover_ = drag_;
            if (!m.down || m.released) {
                drag_ = Edge::None;
                if (save)
                    Alpha::IO::OutputFile(path) << side_ << ' ' << footer_ << ' ' << inspector_[0] << ' '
                                        << inspector_[1] << ' ' << inspector_[2] << '\n';
            }
            m.down = m.pressed = m.released = m.inside = false;
        }
    }
    Status finishPointer(Alpha::Engine::Window* window, bool custom, bool numeric, CursorShape shape) {
        if (!window || !window->isFocused()) {
            cursorSet_ = false;
            return {};
        }
        if (numeric || (!custom && (hover_ == Edge::Left || hover_ == Edge::Right)))
            shape = Alpha::Engine::CursorShape::ResizeHorizontal;
        else if (!custom && hover_ == Edge::Bottom)
            shape = Alpha::Engine::CursorShape::ResizeVertical;
        if (cursorSet_ && cursorWindow_ == window->id() && cursor_ == shape) return {};
        if (auto status = window->setCursor(shape); !status) return status;
        cursorSet_ = true;
        cursorWindow_ = window->id();
        cursor_ = shape;
        return {};
    }
    void draw(Surface& ui) const {
        auto line = [&](Edge edge, Box box) { ui.fill(box, edge == hover_ ? Palette::focus : Palette::border); };
        line(Edge::Left, {left - 1, 40, 3, ui.height - 63});
        line(Edge::Bottom, {0, bottom - 1, right, 3});
        line(Edge::Right, {right - 2, 40, 3, ui.height - 63});
    }
    static Status check(Surface& ui) {
        PanelLayout layout(false);
        ui.begin(nullptr);
        auto move = [&](int x, int y, bool start, bool down) {
            ui.mouse = {.x = float(x), .y = float(y), .down = down, .pressed = start, .inside = true};
            layout.update(ui, false, false, false);
        };
        auto drag = [&](int x, int y, int dx, int dy) {
            move(x, y, true, true);
            if (ui.mouse.pressed)
                return false;
            move(x + dx, y + dy, false, true);
            move(x + dx, y + dy, false, false);
            return true;
        };
        move(0, 0, false, false);
        if (!drag(layout.left, 100, 45, 0) || layout.left != 315 || !drag(layout.right, 200, -60, 0) ||
            layout.right != 1000 || !drag(500, layout.bottom, 0, -70) || layout.bottom != 574)
            return fail("Splitter drag failed");
        layout.update(ui, true, false, false);
        if (layout.right == 1000)
            return fail("Script width lost");
        layout.update(ui, false, false, false);
        if (layout.right != 1000 || !drag(layout.left, 120, 1000, 0) || layout.right - layout.left < 290)
            return fail("Splitter bounds failed");
        return {};
    }
};
}
