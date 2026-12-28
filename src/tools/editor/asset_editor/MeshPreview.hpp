#pragma once

#include "Surface.hpp"
#include <Alpha/Engine/Authoring/MeshPreview.hpp>
#include <Alpha/Engine/Levels/Geometry.hpp>

namespace Editor {
using Alpha::Engine::Authoring::PreviewTiles;
class MeshPreview {
    Authoring::MeshPreview<Alpha::Engine::Levels::Basis, Alpha::Engine::Levels::ModelLight> mesh_;

  public:
    void reset() { mesh_.reset(); }
    void rotate(float dx, float dy) { mesh_.rotate(dx,dy); }
    void invalidate() { mesh_.invalidate(); }
    Status open(const auto& file, const auto& assets, const auto& key, const auto& ext) {
        return mesh_.open(file,assets,key,ext);
    }
    Status draw(Runtime& runtime, Box box, float zoom, PreviewTiles& tiles) {
        return mesh_.draw(runtime,box,zoom,tiles);
    }
    bool library() const { return mesh_.library(); }
    void inspector(Surface& ui, int x, int w, auto&& edit) {
        ui.text({x,100,w,24},std::to_string(mesh_.triangles())+" triangles");
        if (mesh_.library()) {
            if (ui.button({x,132,28,24},"<",false,mesh_.selected()>0)) mesh_.select(mesh_.selected()-1);
            if (ui.button({x+w-28,132,28,24},">",false,mesh_.selected()+1<mesh_.count())) mesh_.select(mesh_.selected()+1);
            ui.text({x+32,132,w-64,24},mesh_.part().name,Palette::text,true);
            auto source = mesh_.part().paint.source;
            if (ui.button({x,162,w,24},"Edit material",false,!source.empty())) { edit(source); return; }
        } else ui.text({x,128,w,24},std::to_string(mesh_.count())+" mesh parts");
        ui.text({x,194,w,24},"Drag to rotate. Wheel to zoom.",Palette::muted);
        ui.text({x,222,w,24},mesh_.warning(),Palette::warning);
    }
};
}
