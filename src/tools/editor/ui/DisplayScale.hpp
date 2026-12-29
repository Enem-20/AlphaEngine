#pragma once

#include <Alpha/Contracts/Graphics.hpp>
#include <algorithm>
#include <cmath>
#include <limits>

namespace Editor {
struct Box {
    int x, y, w, h;
    bool contains(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

// Layout, hit testing and local clips use editor units. Only presentation uses pixels.
class DisplayScale {
    int width_{}, height_{}, percent_{100};
    float x_{1}, y_{1};

    static int automatic(int w, int h) {
        if (w < 1120 || h < 640) return 90;
        const int quarters = int(std::round(std::min(w / 480.f, h / 270.f)));
        return std::clamp(quarters, 4, 12) * 25;
    }
    static int edge(int value, float ratio) { return int(std::round(value * ratio)); }
    static short vertex(short value, float ratio) {
        using Range = std::numeric_limits<short>;
        return short(std::clamp(edge(value, ratio), int(Range::min()), int(Range::max())));
    }
  public:
    void fit(int w, int h, int requested, int minWidth = 1024, int minHeight = 600) {
        w = std::max(w, 1);
        h = std::max(h, 1);
        // Retain the preference when the window is too small for the requested zoom.
        const int limit = std::clamp(std::min(100 * w / minWidth, 100 * h / minHeight), 75, 300);
        percent_ = std::clamp(requested ? requested : automatic(w, h), 75, limit);
        width_ = std::max(1, (100 * w + percent_ / 2) / percent_);
        height_ = std::max(1, (100 * h + percent_ / 2) / percent_);
        x_ = float(w) / width_;
        y_ = float(h) / height_;
    }
    int width() const { return width_; }
    int height() const { return height_; }
    int percent() const { return percent_; }
    float factor() const { return y_; }
    float horizontal(float units) const { return units * x_; }
    bool identity() const { return x_ == 1 && y_ == 1; }
    Box pixels(Box b) const {
        if (identity()) return b;
        const int left = edge(b.x, x_), top = edge(b.y, y_);
        return {left, top, std::max(int(b.w > 0), edge(b.x + b.w, x_) - left),
                           std::max(int(b.h > 0), edge(b.y + b.h, y_) - top)};
    }
    void logical(Alpha::Engine::PointerState& mouse) const {
        mouse.drawableWidth = width_;
        mouse.drawableHeight = height_;
        mouse.x /= x_;
        mouse.pressX /= x_;
        mouse.releaseX /= x_;
        mouse.y /= y_;
        mouse.pressY /= y_;
        mouse.releaseY /= y_;
    }
    // Scene and asset previews also emit quads directly through the public SDK.
    // The game submits its own commands after the editor surface has finished.
    void present(auto& frame, unsigned first) const {
        if (identity()) return;
        frame.filterFrom(first, [&](auto& command) {
            // A detached surface has already converted its own commands to drawable pixels.
            if constexpr (requires { command.layer; })
                if (command.layer == decltype(command.layer)::Window) return true;
            for (auto& p : command.points) {
                p.x = vertex(p.x, x_);
                p.y = vertex(p.y, y_);
            }
            return true;
        });
    }
};
}
