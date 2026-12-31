#pragma once
#include "SplineDraft.hpp"
#include "TransformTool.hpp"
#include <Alpha/Engine/Authoring/DebugDraw.hpp>

namespace Editor {
class SplineHandles {
    using Draw = Authoring::DebugDraw;
    Vec3 start_{};
    std::vector<Vec3> preview_;
    float x_{}, y_{};
    bool dragging_{}, vertical_{};

    static void outline(GameFrame &game, Box box, const Authoring::SplineSettings &settings, Spline3D path,
                        auto project) {
        Draw draw;
        draw.begin(game, box.x, box.y, box.w, box.h, Draw::Paths);
        auto line = [&](Vec3 from, Vec3 to, unsigned color) {
            auto p = project(from), q = project(to);
            if (p.visible && q.visible)
                draw.line({p.x, p.y}, {q.x, q.y}, color);
        };
        const auto steps = std::min(512u, path.segments() * (path.smooth ? 12u : 1u));
        using Kind = Authoring::SplineSettings::Kind;
        auto kind = settings.kind;
        auto side = [&](Vec3 p, float t, float scale) {
            const auto tangent = path.tangent(t);
            float d = std::hypot(tangent.x, tangent.z);
            if (d > .0001f) {
                p.x -= tangent.z * scale / d;
                p.z += tangent.x * scale / d;
            }
            return p;
        };
        Vec3 previous{}, left{}, right{};
        for (unsigned i = 0; i <= steps; ++i) {
            float t = float(i) / steps;
            auto p = path.position(t);
            if (i)
                line(previous, p, Draw::color(Draw::Paths));
            if (kind == Kind::Road || kind == Kind::Bridge || kind == Kind::Fence) {
                auto l = side(p, t, settings.width * .5f), r = side(p, t, -settings.width * .5f);
                if (kind == Kind::Fence) {
                    l = r = p;
                    l.y += settings.height;
                }
                if (i) {
                    line(left, l, Palette::muted);
                    line(right, r, Palette::muted);
                }
                if (!i || i == steps || kind == Kind::Fence)
                    line(l, r, Palette::muted);
                left = l;
                right = r;
            }
            previous = p;
        }
    }

  public:
    bool cancel() { return std::exchange(dragging_, false); }
    bool dragging() const { return dragging_; }
    Status draw(GameFrame &game, Surface &ui, Box frame, const Transform &eye, const Object &camera,
                SplineDraft &draft, bool enabled, float step) {
        const auto &asset = draft.asset();
        const auto project = [&](Vec3 p) { return TransformTool::project(eye, camera, frame, p); };
        auto mx = ui.mouse.x, my = ui.mouse.y;
        auto snap = [step](float n) { return std::round(n / step) * step; };
        if (!enabled || (!ui.mouse.down && !ui.mouse.released))
            cancel();
        if (enabled && ui.mouse.pressed && ui.hover(frame)) {
            unsigned hit = asset.points.size();
            float distance = 121;
            for (unsigned i = 0; i < asset.points.size(); ++i) {
                auto p = project(asset.points[i]);
                float d = (mx - p.x) * (mx - p.x) + (my - p.y) * (my - p.y);
                if (p.visible && d < distance) {
                    hit = i;
                    distance = d;
                }
            }
            if (hit == asset.points.size()) {
                auto p = TransformTool::projectToFloor(eye, camera, frame, mx, my, asset.points.back());
                return draft.add({snap(p.x), snap(p.y), snap(p.z)});
            }
            draft.select(hit);
            start_ = asset.points[hit];
            preview_ = asset.points;
            x_ = mx;
            y_ = my;
            vertical_ = ui.gestures.shift;
            dragging_ = true;
        }
        auto shown = asset.path();
        if (dragging_ && std::abs(mx - x_) + std::abs(my - y_) >= 3) {
            auto p = TransformTool::dragPoint(eye, camera, frame, start_, x_, y_, mx, my, vertical_, snap);
            if (!Levels::same(start_, p)) {
                if (ui.mouse.released) {
                    cancel();
                    if (auto s = draft.move(p); !s)
                        return s;
                    shown = asset.path();
                } else {
                    preview_[draft.selected()] = p;
                    shown.points = preview_;
                }
            }
        }
        if (ui.mouse.released)
            cancel();
        outline(game, frame, asset.settings, shown, project);
        if (!dragging_)
            for (auto marker : draft.markers()) {
                auto p = project(marker);
                if (p.visible && p.x >= frame.x + 3 && p.x < frame.x + frame.w - 3 && p.y >= frame.y + 3 &&
                    p.y < frame.y + frame.h - 3)
                    ui.fill({int(p.x) - 2, int(p.y) - 2, 5, 5}, Palette::warning);
            }
        for (unsigned i = 0; i < shown.points.size(); ++i) {
            auto p = project(shown.points[i]);
            if (!p.visible || p.x < frame.x + 12 || p.x >= frame.x + frame.w - 12 || p.y < frame.y + 10 ||
                p.y >= frame.y + frame.h - 10)
                continue;
            Box handle{int(p.x) - 12, int(p.y) - 10, 24, 20};
            ui.fill(handle, Palette::inset);
            ui.outline(handle, draft.selected() == i ? Palette::warning : Draw::color(Draw::Paths));
            ui.text(handle, std::to_string(i + 1), Palette::heading, true);
        }
        return {};
    }
};
} // namespace Editor
