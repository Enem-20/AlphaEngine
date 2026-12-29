#pragma once

#include "Surface.hpp"
#include "Project.hpp"
#include <cmath>
#include <optional>

namespace Editor {

struct Navigation {
    enum Mode { Idle, Pan, Orbit, Look, Dolly } mode{};
    float dx{}, dy{}, wheel{}, x{}, y{};
    Vec3 travel{};
    bool focus{}, reset{}, context{};

    bool moving() const { return mode != Idle; }
};

class SceneMouse {
    Navigation::Mode mode_{};
    std::uint8_t button_{};
    float x_{}, y_{};
    bool pendingContext_{};
    std::optional<Alpha::Engine::Window> relative_;

  public:
    ~SceneMouse() { cancel(); }
    void cancel() {
        mode_ = Navigation::Idle;
        pendingContext_ = false;
        if (relative_) {
            (void)relative_->setRelativeMouseMode(false);
            relative_.reset();
        }
    }
    Navigation read(Surface& ui, Box area, bool spatial, Window* window, float dt) {
        auto& g = ui.gestures;
        auto& p = ui.mouse;
        Navigation nav;
        if (!mode_ && p.pressed && !g.pressed) {
            g.pressed |= LeftButton;
            g.pressX = p.hasEdgePositions ? p.pressX : p.x;
            g.pressY = p.hasEdgePositions ? p.pressY : p.y;
        }
        if (window)
            g.alt |= window->isKeyDown(Alpha::Engine::Key::LeftAlt) ||
                     window->isKeyDown(Alpha::Engine::Key::RightAlt);
        if (g.wheel && !g.wheelX && !g.wheelY && p.inside) {
            g.wheelX = p.x;
            g.wheelY = p.y;
        }
        if (!mode_ && area.contains(g.pressX, g.pressY)) {
            if (g.pressed & MiddleButton) {
                mode_ = Navigation::Pan;
                button_ = MiddleButton;
            } else if (g.pressed & RightButton) {
                mode_ = spatial ? (g.alt ? Navigation::Dolly : Navigation::Look) : Navigation::Pan;
                button_ = RightButton;
                pendingContext_ = !g.alt;
            } else if (g.alt && (g.pressed & LeftButton)) {
                mode_ = spatial ? Navigation::Orbit : Navigation::Pan;
                button_ = LeftButton;
            }
            x_ = g.pressX;
            y_ = g.pressY;
        }
        if (g.wheel && area.contains(g.wheelX, g.wheelY)) {
            nav.wheel = g.wheel;
            nav.x = g.wheelX;
            nav.y = g.wheelY;
        }
        if (!mode_)
            return nav;
        if ((relative_ && (!window || relative_->id() != window->id() || !window->isFocused())) ||
            (window && window->isKeyPressed(Alpha::Engine::Key::Escape))) {
            cancel();
            return {};
        }
        if (mode_ == Navigation::Look && window) {
            auto key = [&](Alpha::Engine::Key code) { return int(window->isKeyDown(code)); };
            float speed = std::clamp(dt, 0.f, .1f) *
                          (key(Alpha::Engine::Key::LeftShift) || key(Alpha::Engine::Key::RightShift) ? 16.f : 4.f);
            nav.travel = {speed * (key(Alpha::Engine::Key::D) - key(Alpha::Engine::Key::A)),
                          speed * (key(Alpha::Engine::Key::E) - key(Alpha::Engine::Key::Q)),
                          speed * (key(Alpha::Engine::Key::S) - key(Alpha::Engine::Key::W))};
        }
        // Keep the cursor absolute until a drag or keyboard movement starts.
        // Even a zero-delta Look would detach the view from the scene camera.
        if (pendingContext_) {
            if (window && !window->isFocused()) {
                cancel();
                return {};
            }
            pendingContext_ = !nav.wheel && !nav.travel.x && !nav.travel.y && !nav.travel.z &&
                              !((g.held | g.pressed) & (LeftButton | MiddleButton)) &&
                              std::abs(p.x - x_) < 4 && std::abs(p.y - y_) < 4;
            if (pendingContext_) {
                if (!(g.held & RightButton)) {
                    nav.context = ui.hover(area);
                    cancel();
                }
                return nav;
            }
        }
        nav.mode = mode_;
        nav.dx = p.x - x_;
        nav.dy = p.y - y_;
        x_ = p.x;
        y_ = p.y;
        if ((mode_ == Navigation::Look || mode_ == Navigation::Orbit) && window) {
            if (relative_) {
                nav.dx = g.relativeX;
                nav.dy = g.relativeY;
            } else if (window->isFocused() && (g.held & button_) &&
                       window->setRelativeMouseMode(true)) {
                relative_ = *window;
            }
        }
        if (!(g.held & button_))
            cancel();
        p.pressed = p.down = p.released = p.inside = false;
        g.rows = 0;
        return nav;
    }
};

struct CanvasCamera {
    float x{}, y{}, zoom{1};
    int width{}, height{};

    void update(const Navigation& nav, const Object* selection, Box frame, float fit, int w, int h) {
        if (nav.reset || width != w || height != h)
            *this = {w*.5f, h*.5f, 1, w, h};
        if (nav.focus && selection) {
            x = selection->x;
            y = selection->y;
            if (selection->renderable())
                zoom = std::clamp(std::min(w*.625f / selection->width, h*.625f / selection->height), .25f, 32.f);
        }
        if (nav.mode == Navigation::Pan) {
            x -= nav.dx / (fit * zoom);
            y -= nav.dy / (fit * zoom);
        }
        if (nav.wheel) {
            auto next = std::clamp(zoom * std::pow(1.15f, nav.wheel), .25f, 32.f);
            const float delta = (1 / zoom - 1 / next) / fit;
            x += (nav.x - frame.x - frame.w * .5f) * delta;
            y += (nav.y - frame.y - frame.h * .5f) * delta;
            zoom = next;
        }
        x = std::clamp(x, -130.f / zoom, float(w) + 130.f / zoom);
        y = std::clamp(y, -100.f / zoom, float(h) + 100.f / zoom);
    }
};

class SceneCamera {
    static constexpr float rad = .01745329252f;
    using Basis = Alpha::Engine::Levels::Basis;
    Transform eye_;
    float distance_{6};
    bool free_{};

    void rotate(float yaw, float pitch, bool orbit, const Object* selection) {
        const Basis old(eye_.rotation);
        auto& angle = eye_.rotation;
        angle.x = std::clamp(angle.x + pitch, -89.f, 89.f);
        angle.y = std::remainder(angle.y + yaw, 360.f);
        if (!orbit)
            return;
        const Basis now(angle);
        auto& p = eye_.position;
        if (!selection || selection->parts.legacyCamera) {
            p = now.shift(old.shift(p, 0, 0, -distance_), 0, 0, distance_);
            return;
        }
        const auto pivot = selection->placement().transform().position;
        auto project = [&](Vec3 v) {
            return (p.x - pivot.x) * v.x + (p.y - pivot.y) * v.y + (p.z - pivot.z) * v.z;
        };
        const float depth = project(old.back);
        p = now.shift(pivot, project(old.right), project(old.up), depth);
        if (depth > .1f)
            distance_ = depth;
    }

  public:
    Transform eye(const Object& start) const { return free_ ? eye_ : start.placement().transform(); }
    float distance() const { return distance_; }
    void place(Transform eye, float distance) {
        eye_ = eye;
        distance_ = distance;
        free_ = true;
    }
    bool detached() const { return free_; }
    void reset() { free_ = false; }
    Transform update(const Object& camera, const Object* selection, Box frame, const Navigation& nav, const Transform* bounds = nullptr) {
        const float tangent = std::tan(camera.cameraFov() * rad * .5f);
        if (nav.reset || (nav.focus && selection && selection->parts.legacyCamera))
            reset();
        if (!free_) {
            eye_ = camera.placement().transform();
            auto p = eye_.position;
            distance_ = std::max(.25f, std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z));
        }
        if (nav.focus && selection && selection->parts.legacyCamera == false) {
            auto t = bounds ? *bounds : selection->placement().transform();
            float radius =
                std::sqrt(t.scale.x * t.scale.x + t.scale.y * t.scale.y + t.scale.z * t.scale.z) * .5f;
            distance_ = std::clamp(radius * 1.25f / std::sin(camera.cameraFov() * rad * .5f), radius + .2f, 3500.f);
            eye_.position = Basis(eye_.rotation).shift(t.position, 0, 0, distance_);
            free_ = true;
        }
        if (!nav.moving() && !nav.wheel)
            return eye_;
        free_ = true;
        if (nav.mode == Navigation::Look)
            rotate(-nav.dx * .25f, -nav.dy * .25f, false, nullptr);
        if (nav.mode == Navigation::Orbit)
            rotate(-nav.dx * .36f, -nav.dy * .36f, true, selection);
        Basis axes(eye_.rotation);
        auto& p = eye_.position;
        const float unit = 2 * tangent / std::max(1, frame.h);
        if (nav.mode == Navigation::Pan)
            p = axes.shift(p, -nav.dx * unit * distance_, nav.dy * unit * distance_, 0);
        if (nav.mode == Navigation::Look) {
            p = axes.shift(p, nav.travel.x, 0, nav.travel.z);
            p.y += nav.travel.y;
        }
        float wheel = nav.wheel + (nav.mode == Navigation::Dolly ? (nav.dx - nav.dy) * .04f : 0.f);
        if (wheel) {
            float next = std::clamp(distance_ * std::pow(1.15f, -wheel), .15f, 3500.f);
            float dx = nav.wheel ? nav.x - frame.x - frame.w * .5f : 0;
            float dy = nav.wheel ? nav.y - frame.y - frame.h * .5f : 0;
            const float delta = distance_ - next;
            p = axes.shift(p, dx * unit * delta, -dy * unit * delta, -delta);
            distance_ = next;
        }
        return eye_;
    }
};
}
