#pragma once

#include "TransformTool.hpp"
#include <Alpha/Engine/Authoring/WorldNavigation.hpp>

namespace Editor {
// Route handles share the scene's projection, snapping and undo history.
// A drag is a single document edit, even when it spans many preview frames.
class RouteTool {
    using Draw = Authoring::DebugDraw;
    using Route = Authoring::WorldWaypoints;
    int owner_{-1}, page_{-1}, point_{-1};
    std::uint64_t revision_{};
    Vec3 initial_{};
    float x_{}, y_{};
    bool active_{}, link_{}, dragging_{}, moved_{}, vertical_{};

    static Box button(Box frame) { return {frame.x + 6, frame.y + 6, 66, 23}; }
    static bool has(const Object* item, const char* name) {
        return item && item->spatial() && ColliderTool::component(*item, name);
    }
    static Vec3 projectToFloor(Transform eye, const Object& camera, Box frame, float x, float y, Vec3 pivot) {
        auto p = TransformTool::point(eye, camera, frame, x, y, pivot);
        const auto ray = Physics::query::sub(p, eye.position);
        const float t = std::abs(ray.y) > .0001f ? (pivot.y - eye.position.y) / ray.y : 0;
        // In a head-on view the floor projects to a single line. Use the
        // screen plane at the pivot depth until the camera is tilted again.
        if (t > .001f && t < 100) return Physics::query::add(eye.position, Physics::query::mul(ray, t));
        return p;
    }

  public:
    bool capture(Surface& ui, Box frame, Document& doc, bool editing) {
        auto* item = doc.edit.object();
        const bool patrol = has(item, "Patrol"), link = has(item, "NavLink");
        if (!editing || (!patrol && !link) || frame.w < 85 || frame.h < 64) {
            *this = {};
            return false;
        }
        if (owner_ != item->id || page_ != doc.edit.page) {
            *this = {};
            owner_ = item->id;
            page_ = doc.edit.page;
        }
        if (!patrol || !link) link_ = link;
        if (revision_ != doc.revision()) {
            dragging_ = false;
            point_ = -1;
            revision_ = doc.revision();
        }
        return active_ || ui.hover(button(frame));
    }

    void draw(GameFrame& game, Surface& ui, Box frame, Document& doc, const Transform& eye,
              const Object& camera, float step, bool navigating) {
        if (owner_ < 0 || !doc.edit.object() || doc.edit.object()->id != owner_) return;
        const auto toggle = button(frame);
        if (ui.button(toggle, "Route", active_)) {
            active_ = !active_;
            dragging_ = false;
            point_ = -1;
        }
        if (!active_) return;
        auto& item = *doc.edit.object();
        int x = toggle.x + toggle.w + 3;
        auto action = [&](int width, const char* title, bool enabled = true) {
            Box b{x, toggle.y, width, 23};
            x += width + 3;
            return x < frame.x + frame.w && ui.button(b, title, false, enabled);
        };
        if (has(&item, "NavLink") && has(&item, "Patrol") && action(61, link_ ? "Patrol" : "Link")) {
            link_ = !link_;
            point_ = -1;
            dragging_ = false;
        }
        auto part = std::ranges::find(item.components, link_ ? "NavLink" : "Patrol", &Levels::Component::type);
        if (part == item.components.end()) return;
        auto route = Route::read(*part);
        auto save = [&](const char* title, bool checkpoint = true) {
            if (checkpoint) doc.store(title);
            revision_ = doc.revision();
            route.write(*part);
        };
        if (link_) {
            if (action(64, "Swap")) {
                std::swap(route.points[0], route.points[1]);
                save("Reverse navigation link");
            }
        } else {
            const bool picked = point_ >= 0 && unsigned(point_) < route.count;
            if (action(60, "Drop", picked)) {
                for (unsigned i = point_ + 1; i < route.count; ++i) route.points[i - 1] = route.points[i];
                --route.count;
                point_ = -1;
                dragging_ = false;
                save("Remove patrol point");
            }
            if (action(28, "<", picked && point_ > 0)) {
                std::swap(route.points[point_], route.points[point_ - 1]);
                --point_;
                save("Move patrol point earlier");
            }
            if (action(28, ">", picked && point_ >= 0 && unsigned(point_ + 1) < route.count)) {
                std::swap(route.points[point_], route.points[point_ + 1]);
                ++point_;
                save("Move patrol point later");
            }
        }
        const bool inside = ui.hover(frame) && ui.mouse.y >= frame.y + 34 && ui.mouse.y < frame.y + frame.h - 24;
        const auto project = [&](Vec3 p) { return TransformTool::project(eye, camera, frame, p); };
        auto snap = [step](float value) { return std::round(std::clamp(value, -100000.f, 100000.f) / step) * step; };
        auto mx = ui.mouse.x, my = ui.mouse.y;
        if (navigating || (!ui.mouse.down && !ui.mouse.released)) dragging_ = false;
        if (!navigating && ui.mouse.pressed && inside) {
            int hit = -1;
            for (unsigned i = 0; i < route.count; ++i) {
                const auto p = project(route.points[i]);
                if (p.visible && std::abs(mx - p.x) <= 10 && std::abs(my - p.y) <= 10) hit = int(i);
            }
            auto place = [&](Vec3 pivot) {
                auto p = projectToFloor(eye, camera, frame, mx, my, pivot);
                return Vec3{snap(p.x), snap(p.y), snap(p.z)};
            };
            if (hit >= 0) {
                point_ = hit;
                dragging_ = true;
                moved_ = false;
                vertical_ = ui.gestures.shift;
                initial_ = route.points[point_];
                x_ = mx;
                y_ = my;
            } else if (link_) {
                // Place sockets in order, including when both start off screen.
                point_ = (point_ + 1) % 2;
                route.points[point_] = place(item.placement().transform().position);
                save("Place navigation endpoint");
            } else if (route.count < route.points.size()) {
                point_ = int(route.count++);
                route.points[point_] = place(point_ ? route.points[point_ - 1] : item.placement().transform().position);
                save("Add patrol point");
            }
        }
        if (dragging_ && inside && point_ >= 0 && unsigned(point_) < route.count &&
            (moved_ || std::abs(mx - x_) + std::abs(my - y_) >= 3)) {
            auto next = initial_;
            if (vertical_) {
                const auto depth = project(initial_).depth;
                const float units = 2 * depth * std::tan(camera.cameraFov() * Levels::Basis::rad * .5f) / frame.h;
                next.y = snap(initial_.y + (y_ - my) * units);
            } else {
                const auto a = projectToFloor(eye, camera, frame, x_, y_, initial_);
                const auto b = projectToFloor(eye, camera, frame, mx, my, initial_);
                next = {snap(initial_.x + b.x - a.x), snap(initial_.y + b.y - a.y), snap(initial_.z + b.z - a.z)};
            }
            if (!Levels::same(route.points[point_], next)) {
                route.points[point_] = next;
                save(link_ ? "Drag navigation endpoint" : "Drag patrol point", !moved_);
                moved_ = true;
            }
        }
        if (ui.mouse.released) dragging_ = false;

        Draw draw;
        draw.begin(game, frame.x, frame.y + 32, frame.w, frame.h - 56, Draw::Paths);
        const auto color = link_ && !route.transition.enabled ? Palette::error : Draw::color(Draw::Paths);
        route.segments([&](Vec3 a, Vec3 b) {
            const auto p = project(a), q = project(b);
            if (p.visible && q.visible) draw.line({p.x, p.y}, {q.x, q.y}, color);
        });
        for (unsigned i = 0; i < route.count; ++i) {
            const auto p = project(route.points[i]);
            if (!p.visible || p.x < frame.x + 10 || p.x >= frame.x + frame.w - 10 ||
                p.y < frame.y + 43 || p.y >= frame.y + frame.h - 34) continue;
            Box handle{int(p.x) - 9, int(p.y) - 9, 19, 19};
            ui.fill(handle, Palette::inset);
            ui.outline(handle, point_ == int(i) ? Palette::warning : color);
            ui.text(handle, link_ ? (i ? "B" : "A") : std::to_string(i + 1), Palette::heading, true);
        }
        Box foot{frame.x + 4, frame.y + frame.h - 23, frame.w - 8, 20};
        ui.fill(foot, Palette::inset);
        ui.text(foot, link_ ? (route.transition.bidirectional ? "A <-> B    Click to place    Shift-drag for height"
                                                             : "A -> B    Click to place    Shift-drag for height")
                           : "Click to add    Drag to move    Shift-drag for height", Palette::secondary);
    }
};
} // namespace Editor
