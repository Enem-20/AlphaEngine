#pragma once

#include "TransformTool.hpp"

namespace Editor {
class CanvasView {
    Document& document;
    Surface& ui;
    TransformTool& transform;
    std::vector<int> movingBranch_;
    bool dragging_{}, moved_{};
    float dx_{}, dy_{};
    unsigned dragRevision_{};
    int dragPage_{};

  public:
    struct Options {
        Box view, area;
        float fit;
        bool snap, grid, dialogue;
    };
    CanvasCamera canvas;
    CanvasView(Document& doc, Surface& surface, TransformTool& tool)
        : document(doc), ui(surface), transform(tool) {}
    void cancel() { dragging_ = false; }
    bool dragging() const { return dragging_; }
    Status draw(GameFrame& frame, const Navigation& navigation, Options options, bool& styled,
                auto select, auto spriteFor, auto previewSurface) {
        const auto [view, area, fit, snap, grid, dialogue] = options;
        const int cw = document.edit.scene().canvasWidth, ch = document.edit.scene().canvasHeight;
        auto& edit = document.edit;
        auto& objects = edit.scene().objects;
        canvas.update(navigation, edit.object(), view, fit, cw, ch);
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
        fill(area, 0x222222);
        fill(visible, 0x292c30);
        if (grid) {
            const auto gridStep = std::max(16LL, 16LL * std::llround(.5 / scale));
            for (long long i = 0; i < cw; i += gridStep)
                fill(clip({originX + int(i * scale), visible.y, 1, visible.h}, visible),
                         i % 64 ? 0x34373b : 0x414449);
            for (long long i = 0; i < ch; i += gridStep)
                fill(clip({visible.x, originY + int(i * scale), visible.w, 1}, visible),
                         i % 64 ? 0x34373b : 0x414449);
        }
        auto mx = (ui.mouse.x - originX) / scale, my = (ui.mouse.y - originY) / scale;
        if (!navigation.moving() && !dialogue && ui.click(area)) {
            select(-1);
            for (int i = int(objects.size()) - 1; ui.hover(visible) && i >= 0; --i) {
                auto& o = objects[i];
                if (!TransformTool::hit(o,mx,my,spriteFor(o)))
                    continue;
                select(i);
                if (ui.gestures.twice) {
                    canvas.update({.focus = true}, &o, view, fit, cw, ch);
                    break;
                }
                if (transform.rotating()) {
                    transform.begin(document,ui.mouse.x,ui.mouse.y,originX+o.x*scale,originY+o.y*scale);
                    break;
                }
                dx_ = mx - o.x;
                dy_ = my - o.y;
                dragPage_ = edit.page;
                dragRevision_ = document.history().head();
                moved_ = false;
                movingBranch_ = edit.scene().branch(i);
                dragging_ = true;
                break;
            }
        }
        transform.update(document,ui.mouse,snap,view);
        if (!ui.mouse.down ||
            (dragging_ && (dragPage_ != edit.page || dragRevision_ != document.history().head())))
            dragging_ = false;
        if (dragging_ && edit.object()) {
            auto* o = edit.object();
            const int step = snap ? 8 : 1;
            auto coordinate = [step](double value, int end) {
                return int(std::clamp(std::round(value / step) * step, 0., double(end)));
            };
            auto nx = coordinate(mx - dx_, cw);
            auto ny = coordinate(my - dy_, ch);
            if (o->x != nx || o->y != ny) {
                if (!moved_)
                    document.store("Move " + o->name);
                moved_ = true;
                dragRevision_ = document.history().head();
                edit.scene().move(movingBranch_, nx - o->x, ny - o->y);
            }
        } else
            moved_ = false;
        for (int i = 0; i < int(objects.size()); ++i) {
            const auto& o = objects[i];
            if (auto* sprite = spriteFor(o)) {
                styled = true;
                drawn &= TransformTool::sprite(frame,o,originX+o.x*scale,originY+o.y*scale,scale,*sprite,i==edit.index,visible);
                continue;
            }
            if(o.rz) {
                float px=originX+o.x*scale, py=originY+o.y*scale;
                float radius=std::hypot(float(o.width),float(o.height))*scale*.5f;
                if(px+radius>=visible.x && py+radius>=visible.y && px-radius<=visible.x+visible.w && py-radius<=visible.y+visible.h)
                    drawn &= TransformTool::draw(frame,o,px,py,scale,previewSurface(o.material),i==edit.index);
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
            if (i == edit.index) {
                auto outline = clip({rect.x - 2, rect.y - 2, rect.w + 4, rect.h + 4}, area);
                fill({outline.x, outline.y, outline.w, 1}, 0xffa547);
                fill({outline.x, outline.y + outline.h - 1, outline.w, 1}, 0xffa547);
                fill({outline.x, outline.y, 1, outline.h}, 0xffa547);
                fill({outline.x + outline.w - 1, outline.y, 1, outline.h}, 0xffa547);
                for (int px : {l, r})
                    for (int py : {t, b})
                        fill(clip({px - 3, py - 3, 6, 6}, area), 0xffffff);
            }
        }
        if (!drawn) return fail("Scene preview exceeds the draw budget");
        return {};
    }
};
}
