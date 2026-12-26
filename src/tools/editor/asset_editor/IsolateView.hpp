#pragma once
#include "Surface.hpp"
#include <cmath>

namespace Editor {
class IsolateView {
    Box viewport_{}, subject_{};
    float scale_{1}, panX_{}, panY_{};
    bool fit_{true};
    int mapX(int x) const {
        return int(
            std::round(viewport_.x + viewport_.w * .5f + panX_ + (x - subject_.x - subject_.w * .5f) * scale_));
    }
    int mapY(int y) const {
        return int(
            std::round(viewport_.y + viewport_.h * .5f + panY_ + (y - subject_.y - subject_.h * .5f) * scale_));
    }
    void zoom(float ratio, float x, float y) {
        float next = std::clamp(scale_ * ratio, .05f, 64.f);
        panX_ += (x - viewport_.x - viewport_.w * .5f - panX_) * (1 - next / scale_);
        panY_ += (y - viewport_.y - viewport_.h * .5f - panY_) * (1 - next / scale_);
        scale_ = next;
        fit_ = false;
    }

  public:
    void reset() { fit_ = true; }
    float scale() const { return scale_; }
    Box map(Box b) const {
        int x = mapX(b.x), y = mapY(b.y);
        return {x, y, mapX(b.x + b.w) - x, mapY(b.y + b.h) - y};
    }
    void inverse(auto& mouse) const {
        mouse.inside = mouse.inside && viewport_.contains(mouse.x, mouse.y);
        mouse.x = subject_.x + subject_.w * .5f + (mouse.x - viewport_.x - viewport_.w * .5f - panX_) / scale_;
        mouse.y = subject_.y + subject_.h * .5f + (mouse.y - viewport_.y - viewport_.h * .5f - panY_) / scale_;
    }
    void update(Surface& ui, Box view, Box subject, Box bar, bool dragging) {
        viewport_ = view;
        subject_ = subject;
        if (ui.button({bar.x, bar.y, 46, 23}, "Fit", fit_)) reset();
        if (fit_) {
            panX_ = panY_ = 0;
            scale_ = std::clamp(std::min(float(view.w - 48) / std::max(1, subject.w),
                                         float(view.h - 48) / std::max(1, subject.h)),
                                .05f, 8.f);
        }
        float cx = view.x + view.w * .5f, cy = view.y + view.h * .5f;
        if (ui.button({bar.x + 50, bar.y, 24, 23}, "-")) zoom(.8f, cx, cy);
        if (ui.button({bar.x + 78, bar.y, 62, 23}, std::to_string(int(std::round(scale_ * 100))) + "%")) {
            scale_ = 1;
            panX_ = panY_ = 0;
            fit_ = false;
        }
        if (ui.button({bar.x + 144, bar.y, 24, 23}, "+")) zoom(1.25f, cx, cy);
        if (dragging) return;
        auto& g = ui.gestures;
        if (g.wheel && view.contains(g.wheelX, g.wheelY)) zoom(std::pow(1.15f, g.wheel), g.wheelX, g.wheelY);
        if ((g.held & MiddleButton) && ui.hover(view)) {
            fit_ = false;
            panX_ += g.relativeX;
            panY_ += g.relativeY;
        }
    }
    bool project(GameFrame& frame, auto& command) const {
        auto a = command.points[0], b = command.points[2];
        int x = mapX(a.x), y = mapY(a.y), r = mapX(b.x), d = mapY(b.y);
        int left = std::max(x, viewport_.x), top = std::max(y, viewport_.y);
        int right = std::min(r, viewport_.x + viewport_.w), bottom = std::min(d, viewport_.y + viewport_.h);
        if (left >= right || top >= bottom) return false;
        if (command.surface.material && (left != x || top != y || right != r || bottom != d)) {
            auto style = *command.surface.material;
            style.offsetU += style.scaleU * float(left - x) / (r - x);
            style.offsetV += style.scaleV * float(top - y) / (d - y);
            style.scaleU *= float(right - left) / (r - x);
            style.scaleV *= float(bottom - top) / (d - y);
            command.surface.material = frame.style(std::move(style));
        }
        command.points[0] = {short(left), short(top)};
        command.points[1] = {short(right), short(top)};
        command.points[2] = {short(right), short(bottom)};
        command.points[3] = {short(left), short(bottom)};
        return true;
    }
};
}
