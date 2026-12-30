#pragma once
#include "EditorProject.hpp"
#include "AssetDrop.hpp"
#include "MeshPreview.hpp"
#include "SpritePanel.hpp"
#include <Alpha/Engine/MaterialDocument.hpp>

namespace Editor {
class AssetPreview {
    using Path = std::filesystem::path;
    MeshPreview mesh_;
    float zoom_{1}, lastX_{}, lastY_{}, panX_{}, panY_{};
    bool moving_{}, image_{};
    std::string key_;
    Status picture(GameFrame& frame, Surface& ui, Box box) {
        if (slicing()) {
            if (sprites.count()>1 || sprites.tab==SpriteEditor::Animation)
                if (auto status = SpritePanel::timeline(sprites,frame,ui,box); !status) return status;
            if (sprites.tab==SpriteEditor::Animation || (sprites.tab==SpriteEditor::Borders && sprites.stretched))
                return SpritePanel::preview(sprites,frame,box);
        }
        const auto scale = std::min(float(box.w)/sprites.width, float(box.h)/sprites.height)*zoom_;
        const int w = std::max(1,int(sprites.width*scale)), h = std::max(1,int(sprites.height*scale));
        panX_ = std::clamp(panX_, -std::max(0,w-box.w)*.5f, std::max(0,w-box.w)*.5f);
        panY_ = std::clamp(panY_, -std::max(0,h-box.h)*.5f, std::max(0,h-box.h)*.5f);
        Box image{box.x+(box.w-w)/2+int(panX_), box.y+(box.h-h)/2+int(panY_), w,h};
        const int left = std::max(box.x,image.x), top = std::max(box.y,image.y);
        const int cw = std::min(box.x+box.w,image.x+w)-left, ch = std::min(box.y+box.h,image.y+h)-top;
        Material m;
        m.texture = key_;
        m.filter = "nearest";
        m.blend = "alpha";
        m.offsetU = float(left-image.x)/w;
        m.offsetV = float(top-image.y)/h;
        m.scaleU = float(cw)/w;
        m.scaleV = float(ch)/h;
        if (!frame.fill(left,top,cw,ch,0xffffff,{.material=frame.style(std::move(m))}))
            return fail("Cannot preview texture");
        if (auto status = sprites.draw(ui,box,image); !status) warning = status.error();
        return {};
    }
  public:
    SpriteEditor sprites;
    std::string warning;
    Path path;
    bool active() const { return !path.empty(); }
    bool image() const { return image_; }
    bool slicing() const { return active() && image_ && sprites.editing; }
    void close() { if (active()) *this = AssetPreview{}; }
    void reset() {
        panX_ = panY_ = 0;
        zoom_ = 1;
        mesh_.reset();
    }
    Status open(Runtime& runtime, const Path& file, const Path& assets) {
        *this = AssetPreview{};
        auto ext = AssetImport::extension(file);
        key_ = file.lexically_relative(assets).generic_string();
        if (key_.empty() || key_.starts_with("..")) return fail("Preview requires a project asset");
        if (ext==".mat" && key_.starts_with("materials/sprites/")) {
            auto bytes = Editor::project.files().read(file);
            if (!bytes) return fail(bytes.error());
            auto material = Alpha::Engine::MaterialDocument::decode(std::as_bytes(std::span(*bytes)));
            if (material && ModelImport::image((**material).texture)) {
                auto& paint = **material;
                auto texture = runtime.resources().load<Texture>(paint.texture);
                if (texture && (**texture).width && (**texture).height) {
                    sprites.open(paint.texture,(**texture).width,(**texture).height);
                    if (sprites.restore(key_,paint,*bytes,assets)) {
                        key_=paint.texture;
                        image_=true;
                        path=file;
                        return {};
                    }
                }
            }
        }
        image_ = ModelImport::image(file);
        if (image_) {
            auto texture = runtime.resources().load<Texture>(key_);
            if (!texture) return fail(texture.error());
            if (!(**texture).width || !(**texture).height) return fail("Empty texture");
            sprites.open(key_, (**texture).width, (**texture).height);
        } else if (auto status = mesh_.open(file,assets,key_,ext); !status) {
            *this = AssetPreview{};
            return status;
        }
        path = file;
        return {};
    }
    Status draw(Runtime& runtime, Surface& ui, Box area, PreviewTiles& tiles) {
        if (area.w < 100 || area.h < 68) return {};
        auto& frame = runtime.draw();
        Box box{area.x,area.y+32,area.w,area.h-32};
        ui.fill({area.x,area.y,area.w,32},Palette::background);
        if (ui.button({area.x+6,area.y+4,62,24},"Scene")) { close(); return {}; }
        if (ui.button({area.x+72,area.y+4,46,24},"Fit")) reset();
        ui.text({area.x+126,area.y+4,area.w-130,24},path.filename().string());
        const auto& mouse = ui.mouse;
        bool pan = ui.gestures.pressed & (Editor::MiddleButton | Editor::RightButton);
        if (ui.hover(box) && ((mouse.pressed && !slicing()) || (image_ && pan))) {
            moving_ = true;
            lastX_ = mouse.x;
            lastY_ = mouse.y;
        }
        if (!mouse.down && !(ui.gestures.held & (Editor::MiddleButton | Editor::RightButton))) moving_ = false;
        if (moving_) {
            float dx = mouse.x - lastX_, dy = mouse.y - lastY_;
            if (image_) { panX_ += dx; panY_ += dy; }
            else mesh_.rotate(dx,dy);
            lastX_ = mouse.x;
            lastY_ = mouse.y;
        }
        const auto& g = ui.gestures;
        if (g.wheel && box.contains(g.wheelX,g.wheelY)) {
            zoom_ = std::clamp(zoom_*std::pow(1.14f,g.wheel),.15f,12.f);
            mesh_.invalidate();
        }
        if (!frame.fill(box.x,box.y,box.w,box.h,0x202328)) return fail("Cannot draw preview");
        if (image_) return picture(frame,ui,box);
        return mesh_.draw(runtime,box,zoom_,tiles);
    }
    void inspector(Surface& ui, int x, int w, auto&& field, auto&& save, auto&& edit, auto&& slice) {
        ui.text({x,44,w,26},image_ ? "Texture" : mesh_.library() ? "Material" : "Model",Palette::text);
        ui.text({x,74,w,24},path.filename().string());
        if (!image_) return mesh_.inspector(ui,x,w,edit);
        ui.text({x,100,w,24},std::to_string(sprites.width)+" x "+std::to_string(sprites.height)+" px");
        if (ui.button({x,132,w,26},"Sprite Editor",sprites.editing)) sprites.editing = !sprites.editing;
        if (!sprites.editing) return;
        SpritePanel::inspector(sprites,ui,x,w,field,save,slice);
    }
};
}
