#pragma once
#include "MaterialDraft.hpp"
#include "MeshPreview.hpp"
#include "StageField.hpp"

namespace Editor {
class MaterialPreview {
    Authoring::MeshPreview<Levels::Basis, Levels::ModelLight> mesh_;
    int mode_{};
    float zoom_{1}, lastX_{}, lastY_{};
    bool rotating_{}, dirtyMesh_{true};
  public:
    void invalidate() { dirtyMesh_ = true; }
    void hierarchy(Surface& ui, int width, int bottom, StageField& field) {
        ui.text({10,44,width-20,24}, "Material preview", Palette::heading);
        static constexpr std::string_view modes[]{"Plane", "Sphere", "Cube"};
        field.selector(ui, {6,76,width-12,24}, "shape", modes, mode_, [this](int next) {
            mode_ = next;
            dirtyMesh_ = true;
            zoom_ = 1;
        });
        if (bottom >= 130) ui.text({10,106,width-20,24}, "Wheel to zoom", Palette::muted);
        if (bottom >= 156 && mode_) ui.text({10,132,width-20,24}, "Drag to rotate", Palette::muted);
    }
    Status draw(Runtime& runtime, Surface& ui, Box region, PreviewTiles& tiles, bool busy,
                bool& close, auto request, const MaterialDraft& model_) {
        int x = region.x, y = region.y, w = region.w;
        ui.fill({x,y,w,32},Palette::background);
        if (ui.button({x+5,y+4,66,23},"Scene")) { close = true; return {}; }
        if (ui.button({x+76,y+4,48,23},"Fit")) { zoom_ = 1; mesh_.reset(); }
        if (ui.button({x+129,y+4,90,23},busy ? "Building" : "Reload",false,!busy)) request();
        ui.text({x+226,y+4,std::max(0,w-230),23},"Blank parameters use preview defaults",Palette::muted);
        Box area{x,y+32,w,region.h-32};
        if (area.h <= 0 || w <= 0) return {};
        auto& frame = runtime.draw();
        if (!frame.fill(area.x,area.y,w,area.h,0x202225))
            return fail("Material preview exceeds frame budget");
        if (!model_.warning.empty()) {
            ui.text({x+8,y+50,w-16,30},model_.warning,Palette::error);
            return {};
        }
        if (ui.hover(area)) {
            if (auto wheel = ui.zoomSteps(area)) zoom_ = std::clamp(zoom_ * std::pow(1.12f, wheel),.2f,4.f);
            if (ui.mouse.pressed) { rotating_ = true; lastX_ = ui.mouse.x; lastY_ = ui.mouse.y; }
        }
        if (!ui.mouse.down) rotating_ = false;
        if (mode_) {
            if (dirtyMesh_) {
                if (auto s = mesh_.primitive(mode_ == 1 ? "sphere" : "cube", model_.sample); !s) return s;
                dirtyMesh_ = false;
            }
            if (rotating_) {
                mesh_.rotate(ui.mouse.x - lastX_,ui.mouse.y - lastY_);
                lastX_ = ui.mouse.x;
                lastY_ = ui.mouse.y;
            }
            return mesh_.draw(runtime,area,zoom_,tiles);
        }
        int side = std::min(w,area.h);
        int size = std::max(1,int(side * .8f * zoom_));
        int shown = std::min(side,size);
        int left = x + (w-shown)/2, top = area.y + (area.h-shown)/2;
        auto paint = model_.sample;
        float portion = float(shown)/size;
        paint.offsetU += (1-portion)*paint.scaleU*.5f;
        paint.offsetV += (1-portion)*paint.scaleV*.5f;
        paint.scaleU *= portion;
        paint.scaleV *= portion;
        if (!frame.fill(left,top,shown,shown,0xffffff,{.material=frame.style(std::move(paint))}))
            return fail("Material preview exceeds frame budget");
        return {};
    }
};
}
