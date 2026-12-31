#pragma once

#include "TransformTool.hpp"
#include "Marquee.hpp"

namespace Editor {
class CanvasView {
    Document& source_;
    Surface& ui;
    TransformTool& transform;
    std::vector<int> movingBranch_;
    bool dragging_{}, moved_{};
    float dx_{}, dy_{};
    std::uint64_t dragRevision_{};
    int dragPage_{};
    Marquee marquee_;

  public:
    struct Options {
        Box view, area;
        float fit;
        bool snap, grid, dialogue, readOnly{};
        Marquee* shared{};
        Document* projection{};
    };
    CanvasCamera canvas;
    CanvasView(Document& doc, Surface& surface, TransformTool& tool)
        : source_(doc), ui(surface), transform(tool) {}
    void cancel() {
        dragging_ = false;
        movingBranch_.clear();
        marquee_.cancel();
    }
    bool dragging() const { return dragging_; }
    template<class Backdrop = std::nullptr_t>
    Status draw(GameFrame& frame, const Navigation& navigation, Options options, bool& styled,
                auto select, auto selectGroup, auto spriteFor, auto previewSurface, Backdrop backdrop = {}) {
        const auto [view, area, fit, snap, grid, dialogue, readOnly, shared, projection] = options;
        auto& document = projection ? *projection : source_;
        if (readOnly) {
            transform.cancel();
            dragging_ = false;
            movingBranch_.clear();
        }
        constexpr bool overlay = !std::is_same_v<Backdrop, std::nullptr_t>;
        auto& marquee = shared ? *shared : marquee_;
        const int cw = document.edit.scene().canvasWidth, ch = document.edit.scene().canvasHeight;
        auto& edit = document.edit;
        auto& objects = edit.scene().objects;
        const int camera = overlay ? edit.scene().camera() : -1;
        const unsigned mask = camera >= 0 ? objects[camera].cameraMask() : ~0u;
        auto onCanvas = [mask](const Object& object) {
            return !object.spatial() && (!object.renderable() || (object.renderMask() & mask));
        };
        auto selected2D = [&] { return edit.object() && onCanvas(*edit.object()); };
        canvas.update(navigation, selected2D() ? edit.object() : nullptr, view, fit, cw, ch);
        const float scale = fit * canvas.zoom;
        const int originX = int(std::lround(view.x + view.w * .5f - canvas.x * scale));
        const int originY = int(std::lround(view.y + view.h * .5f - canvas.y * scale));
        auto clip = [](Box r, Box bounds) {
            int l = std::max(r.x, bounds.x), t = std::max(r.y, bounds.y);
            int rgt = std::min(r.x + r.w, bounds.x + bounds.w);
            int btm = std::min(r.y + r.h, bounds.y + bounds.h);
            return Box{l, t, std::max(0, rgt - l), std::max(0, btm - t)};
        };
        const auto visible = clip({originX, originY, int(cw * scale), int(ch * scale)}, area);
        bool drawn = true;
        auto fill = [&](Box box, unsigned rgb, const Material* material = nullptr) {
            if (box.w > 0 && box.h > 0)
                drawn &= frame.fill(box.x, box.y, box.w, box.h, rgb, {.material = material});
        };
        auto selectionOutline = [&](const Object& object, const SpriteClip* sprite, bool active) {
            auto bounds = TransformTool::canvasBounds(object, originX + object.x * scale,
                                                       originY + object.y * scale, scale, sprite);
            const auto outline = clip({bounds.x - 2, bounds.y - 2, bounds.w + 4, bounds.h + 4}, area);
            if (!outline.w || !outline.h) return;
            const unsigned color = active ? Palette::activeHandle : Palette::handle;
            fill({outline.x, outline.y, outline.w, 1}, color);
            fill({outline.x, outline.y + outline.h - 1, outline.w, 1}, color);
            fill({outline.x, outline.y, 1, outline.h}, color);
            fill({outline.x + outline.w - 1, outline.y, 1, outline.h}, color);
        };
        auto marker = [&](const Object& o) { return TransformTool::marker(originX + o.x * scale, originY + o.y * scale); };
        auto mx = (ui.mouse.x - originX) / scale, my = (ui.mouse.y - originY) / scale;
        const bool pointing = !navigation.moving() && !dialogue && ui.hover(area) && !dragging_ &&
                              !marquee.active() && !transform.dragging() &&
                              (ui.mouse.pressed || (!ui.mouse.down && !ui.mouse.released));
        bool gizmoHit = false;
        if (!readOnly && !navigation.context && transform.gizmoEnabled() && pointing && ui.hover(visible) && selected2D() &&
            edit.selected(edit.index)) {
            const auto& active = *edit.object();
            const float cx = originX + active.x * scale, cy = originY + active.y * scale;
            const float radius = std::clamp(std::max(active.width, active.height) * scale * .5f + 18.f, 30.f, 72.f);
            const int axis = TransformTool::hit2D(ui.mouse.x, ui.mouse.y, cx, cy, radius, transform.mode());
            gizmoHit = axis >= 0;
            if (gizmoHit && ui.mouse.pressed) {
                transform.selectAxis(axis);
                transform.begin(document, ui.mouse.x, ui.mouse.y, cx, cy);
            }
        }
        int hit = -1;
        if (!gizmoHit && pointing && (ui.mouse.pressed || navigation.context)) {
            auto originalSelection = edit.selection();
            for (int i = int(objects.size()) - 1; ui.hover(visible) && i >= 0; --i) {
                auto& o = objects[i];
                if (!onCanvas(o)) continue;
                if (o.renderable() ? !TransformTool::hit(o, mx, my, spriteFor(o))
                                   : !marker(o).contains(ui.mouse.x, ui.mouse.y))
                    continue;
                hit = i;
                if (navigation.context) break;
                const bool wasSelected = edit.selected(i);
                if (wasSelected && !ui.gestures.control && !ui.gestures.shift)
                    selectGroup(edit.selection(), i, edit.index);
                else
                    select(i, ui.gestures.control || ui.gestures.shift);
                if (ui.gestures.twice) {
                    canvas.update({.focus = true}, &o, view, fit, cw, ch);
                    break;
                }
                if (readOnly || transform.gizmoEnabled() || !wasSelected || ui.gestures.control || ui.gestures.shift ||
                    !edit.selected(i))
                    break;
                if (transform.mode() != TransformTool::Mode::Move) {
                    transform.selectAxis(0);
                    transform.begin(document,ui.mouse.x,ui.mouse.y,originX+o.x*scale,originY+o.y*scale);
                    break;
                }
                dx_ = mx - o.x;
                dy_ = my - o.y;
                dragPage_ = edit.page;
                dragRevision_ = document.revision();
                moved_ = false;
                movingBranch_.clear();
                Links links;
                if (!links.resolve(objects))
                    return fail("Cannot move an invalid hierarchy");
                const auto owners = TransformTool::transformOwners(links, objects, edit.selection(), false);
                for (int index : links.order)
                    if (owners[index] >= 0) movingBranch_.push_back(index);
                dragging_ = true;
                break;
            }
            if (navigation.context) {
                if (!overlay || hit >= 0) select(hit, false);
            } else if ((!overlay || hit >= 0) && (hit < 0 || !std::ranges::contains(originalSelection, hit))) {
                const bool additive = ui.gestures.control || ui.gestures.shift;
                if (hit < 0 && !additive) select(-1, false);
                if (!additive) originalSelection.clear();
                marquee.begin(ui.mouse, hit, std::move(originalSelection));
            }
        }
        auto collect = [&](float left, float top, float right, float bottom, auto include) {
            for (int i = 0; i < int(objects.size()); ++i) {
                const auto& object = objects[i];
                if (!onCanvas(object)) continue;
                const float cx = originX + object.x * scale, cy = originY + object.y * scale;
                auto bounds = clip(object.renderable() ? TransformTool::canvasBounds(object, cx, cy, scale, spriteFor(object))
                                                       : marker(object), visible);
                if (!bounds.w || !bounds.h || bounds.x + bounds.w < left || bounds.x > right ||
                    bounds.y + bounds.h < top || bounds.y > bottom)
                    continue;
                include(i);
            }
        };
        std::optional<Box> border;
        if constexpr (overlay) {
            if (navigation.moving()) marquee.cancel();
            if (auto result = backdrop(hit >= 0 || gizmoHit || dragging_ || navigation.moving(), collect); !result)
                return result;
        } else {
            border = marquee.update(ui.mouse, navigation.moving(), area, int(objects.size()), collect, selectGroup);
            fill(area, ui.color(Palette::inset));
            fill(visible, ui.color(Palette::surface));
        }
        if (grid) {
            const auto gridStep = std::max(16LL, 16LL * std::llround(.5 / scale));
            for (long long i = 0; i < cw; i += gridStep)
                fill(clip({originX + int(i * scale), visible.y, 1, visible.h}, visible),
                         ui.color(i % 64 ? Palette::panel : Palette::button));
            for (long long i = 0; i < ch; i += gridStep)
                fill(clip({visible.x, originY + int(i * scale), visible.w, 1}, visible),
                         ui.color(i % 64 ? Palette::panel : Palette::button));
        }
        if (selected2D()) transform.update(document,ui.mouse,snap,view,{},scale,projection != nullptr);
        if (transform.gizmoEnabled() || !ui.mouse.down ||
            (dragging_ && (dragPage_ != edit.page || dragRevision_ != document.revision())))
            dragging_ = false;
        if (dragging_ && selected2D()) {
            auto* o = edit.object();
            const int step = snap ? transform.snapMove2D() : 1;
            auto coordinate = [step](double value, int end) {
                return int(std::clamp(std::round(value / step) * step, 0., double(end)));
            };
            auto nx = coordinate(mx - dx_, cw);
            auto ny = coordinate(my - dy_, ch);
            if (o->x != nx || o->y != ny) {
                if (!moved_ && !projection)
                    document.store("Move " + o->name);
                moved_ = true;
                dragRevision_ = document.revision();
                edit.scene().move(movingBranch_, nx - o->x, ny - o->y);
            }
        } else
            moved_ = false;
        const auto selected = edit.selection();
        for (int i = 0; i < int(objects.size()); ++i) {
            const auto& o = objects[i];
            if (!onCanvas(o)) continue;
            const bool highlighted = std::ranges::contains(selected, i) || marquee.contains(i);
            if (!o.renderable()) {
                if (!readOnly) TransformTool::drawMarker(ui, visible, marker(o), highlighted);
                continue;
            }
            const auto* sprite = spriteFor(o);
            if (sprite) {
                styled = true;
                drawn &= TransformTool::sprite(frame,o,originX+o.x*scale,originY+o.y*scale,scale,*sprite,i==edit.index,visible);
                if (highlighted)
                    selectionOutline(o, sprite, i == edit.index);
                continue;
            }
            if(o.rz) {
                float px=originX+o.x*scale, py=originY+o.y*scale;
                float radius=std::hypot(float(o.width),float(o.height))*scale*.5f;
                if(px+radius>=visible.x && py+radius>=visible.y && px-radius<=visible.x+visible.w && py-radius<=visible.y+visible.h)
                    drawn &= TransformTool::draw(frame,o,px,py,scale,previewSurface(o.material),i==edit.index);
                if (highlighted)
                    selectionOutline(o, sprite, i == edit.index);
                continue;
            }
            int l = originX + int((o.x - o.width * .5f) * scale);
            int t = originY + int((o.y - o.height * .5f) * scale);
            int r = originX + int((o.x + o.width * .5f) * scale);
            int b = originY + int((o.y + o.height * .5f) * scale);
            auto rect = clip({l, t, std::max(1, r - l), std::max(1, b - t)}, visible);
            if (!rect.w || !rect.h)
                continue;
            const Material* surface = previewSurface(o.material);
            if (surface && (rect.x != l || rect.y != t || rect.w != r - l || rect.h != b - t)) {
                Material cropped = *surface;
                cropped.offsetU = float(rect.x - l) / std::max(1, r - l);
                cropped.offsetV = float(rect.y - t) / std::max(1, b - t);
                cropped.scaleU = float(rect.w) / std::max(1, r - l);
                cropped.scaleV = float(rect.h) / std::max(1, b - t);
                surface = frame.style(std::move(cropped));
            }
            fill(rect, o.rgb(), surface);
            if (highlighted) {
                auto outline = clip({rect.x - 2, rect.y - 2, rect.w + 4, rect.h + 4}, area);
                const unsigned outlineColor = i == edit.index ? Palette::activeHandle : Palette::handle;
                fill({outline.x, outline.y, outline.w, 1}, outlineColor);
                fill({outline.x, outline.y + outline.h - 1, outline.w, 1}, outlineColor);
                fill({outline.x, outline.y, 1, outline.h}, outlineColor);
                fill({outline.x + outline.w - 1, outline.y, 1, outline.h}, outlineColor);
                if (i == edit.index)
                    for (int px : {l, r})
                        for (int py : {t, b})
                            fill(clip({px - 3, py - 3, 6, 6}, area), 0xffffff);
            }
        }
        if (!readOnly && transform.gizmoEnabled() && !dialogue && selected2D() && edit.selected(edit.index)) {
            const auto& active = *edit.object();
            const float cx = originX + active.x * scale, cy = originY + active.y * scale;
            const float radius = std::clamp(std::max(active.width, active.height) * scale * .5f + 18.f, 30.f, 72.f);
            if (transform.mode() == TransformTool::Mode::Collider)
                TransformTool::collider2D(frame, visible, active, float(originX), float(originY), scale);
            TransformTool::draw2D(ui, visible, cx, cy, radius, transform.mode(), transform.activeAxis());
        }
        if (border) {
            const auto& marqueeBox = *border;
            const unsigned color = Palette::handle;
            fill(clip({marqueeBox.x, marqueeBox.y, marqueeBox.w, 1}, area), color);
            fill(clip({marqueeBox.x, marqueeBox.y + marqueeBox.h, marqueeBox.w, 1}, area), color);
            fill(clip({marqueeBox.x, marqueeBox.y, 1, marqueeBox.h}, area), color);
            fill(clip({marqueeBox.x + marqueeBox.w, marqueeBox.y, 1, marqueeBox.h}, area), color);
        }
        if (!drawn) return fail("Scene preview exceeds the draw budget");
        return {};
    }
};
}
