#pragma once

#include "Surface.hpp"
#include "Project.hpp"
#include <cmath>

namespace Editor {

struct Navigation {
    enum Mode { Idle, Pan, Orbit, Look, Dolly } mode{};
    float dx{}, dy{}, wheel{}, x{}, y{};
    Vec3 travel{};
    bool focus{}, reset{};

    bool moving() const { return mode != Idle; }
};

class SceneMouse {
    Navigation::Mode mode_{};
    SDL_MouseButtonFlags button_{};
    float x_{}, y_{};
    SDL_WindowID relative_{};

  public:
    ~SceneMouse() { cancel(); }
    void cancel() {
        mode_ = Navigation::Idle;
        if (relative_) {
            if (auto* window = SDL_GetWindowFromID(relative_))
                SDL_SetWindowRelativeMouseMode(window, false);
            relative_ = 0;
        }
    }
    Navigation read(Surface& ui, Box area, bool spatial, Window* window, float dt) {
        auto& g = ui.gestures;
        auto& p = ui.mouse;
        Navigation nav;
        if (!mode_ && p.pressed && !(g.pressed & SDL_BUTTON_LMASK)) {
            g.pressed |= SDL_BUTTON_LMASK;
            g.pressX = p.hasEdgePositions ? p.pressX : p.x;
            g.pressY = p.hasEdgePositions ? p.pressY : p.y;
        }
        if (window)
            g.alt |= window->isKeyDown(SDL_SCANCODE_LALT) || window->isKeyDown(SDL_SCANCODE_RALT);
        if (g.wheel && !g.wheelX && !g.wheelY && p.inside) {
            g.wheelX = p.x;
            g.wheelY = p.y;
        }
        if (!mode_ && area.contains(g.pressX, g.pressY)) {
            if (g.pressed & SDL_BUTTON_MMASK) {
                const bool shift = window && (window->isKeyDown(SDL_SCANCODE_LSHIFT) ||
                                              window->isKeyDown(SDL_SCANCODE_RSHIFT));
                mode_ = spatial && shift ? Navigation::Orbit : Navigation::Pan;
                button_ = SDL_BUTTON_MMASK;
            } else if (g.pressed & SDL_BUTTON_RMASK) {
                mode_ = spatial ? (g.alt ? Navigation::Dolly : Navigation::Look) : Navigation::Pan;
                button_ = SDL_BUTTON_RMASK;
            } else if (g.alt && (g.pressed & SDL_BUTTON_LMASK)) {
                mode_ = spatial ? Navigation::Orbit : Navigation::Pan;
                button_ = SDL_BUTTON_LMASK;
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
        if ((relative_ && SDL_GetKeyboardFocus() != SDL_GetWindowFromID(relative_)) ||
            (window && window->isKeyPressed(SDL_SCANCODE_ESCAPE))) {
            cancel();
            return {};
        }
        nav.mode = mode_;
        nav.dx = p.x - x_;
        nav.dy = p.y - y_;
        x_ = p.x;
        y_ = p.y;
        if ((mode_ == Navigation::Look || mode_ == Navigation::Orbit) && window) {
            if (relative_)
                SDL_GetRelativeMouseState(&nav.dx, &nav.dy);
            else if (auto* focused = SDL_GetKeyboardFocus(); focused && (g.held & button_) &&
                                                             !SDL_GetWindowRelativeMouseMode(focused) &&
                                                             SDL_SetWindowRelativeMouseMode(focused, true)) {
                relative_ = SDL_GetWindowID(focused);
                SDL_GetRelativeMouseState(nullptr, nullptr);
            }
        }
        if (mode_ == Navigation::Look && window) {
            auto key = [&](int code) { return int(window->isKeyDown(code)); };
            float speed = std::clamp(dt, 0.f, .1f) *
                          (key(SDL_SCANCODE_LSHIFT) || key(SDL_SCANCODE_RSHIFT) ? 16.f : 4.f);
            nav.travel = {speed * (key(SDL_SCANCODE_D) - key(SDL_SCANCODE_A)),
                          speed * (key(SDL_SCANCODE_E) - key(SDL_SCANCODE_Q)),
                          speed * (key(SDL_SCANCODE_S) - key(SDL_SCANCODE_W))};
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
        if (!selection || selection->role == "Camera") {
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
        const float tangent = std::tan(camera.width * rad * .5f);
        if (nav.reset || (nav.focus && selection && selection->role == "Camera"))
            reset();
        if (!free_) {
            eye_ = camera.placement().transform();
            auto p = eye_.position;
            distance_ = std::max(.25f, std::sqrt(p.x * p.x + p.y * p.y + p.z * p.z));
        }
        if (nav.focus && selection && selection->role != "Camera") {
            auto t = bounds ? *bounds : selection->placement().transform();
            float radius =
                std::sqrt(t.scale.x * t.scale.x + t.scale.y * t.scale.y + t.scale.z * t.scale.z) * .5f;
            distance_ = std::clamp(radius * 1.25f / std::sin(camera.width * rad * .5f), radius + .2f, 3500.f);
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
