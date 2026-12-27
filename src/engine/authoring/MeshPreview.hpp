#pragma once

#include "PreviewModel.hpp"
#include "PreviewTiles.hpp"
#include <Alpha/Engine/GameMesh.hpp>
#include <cmath>

namespace Alpha::Engine::Authoring {
template<class Basis, class ModelLight>
class MeshPreview {
    using Path = std::filesystem::path;
    PreviewModel model_;
    struct Projection {
        struct Face {
            DrawCommand::Point points[3];
            unsigned color;
            unsigned short part;
            DrawCommand::TriangleUV mapping;
        };
        std::vector<Face> faces;
        Status batch(auto&& emit) { return emit(); }
        bool submit(const DrawCommand& face) {
            faces.push_back({{face.points[0],face.points[1],face.points[2]}, face.color,face.surface.page,face.mapping});
            return true;
        }
    };
    Projection projection_;
    GameMeshRenderer meshes_;
    bool tiled_{};
    std::vector<const Material*> styles_;
    float yaw_{35}, pitch_{-20}, zoom_{};
    int width_{}, height_{}, current_{};
    bool dirty_{true};
    Status project(Runtime& runtime, const auto& box, float zoom, PreviewTiles& tiles) {
        auto& meshes = meshes_;
        projection_.faces.clear();
        auto pose = Transform{.position={-model_.center.x/model_.radius, -model_.center.y/model_.radius, -model_.center.z/model_.radius},
                              .scale={1/model_.radius,1/model_.radius,1/model_.radius}};
        auto eye = Transform{.rotation={pitch_,-yaw_,0}};
        eye.position = Basis(eye.rotation).world({0,0,3});
        float aspect = float(box.h) / box.w;
        float fov = 2.f * std::atan(.4f * std::max(1.f,aspect) / zoom) / Basis::rad;
        if (auto status = meshes.begin(box.w,box.h,eye,Camera3D{fov}); !status) return status;
        ModelLight light(pose,eye);
        for (unsigned i = 0; i < model_.parts.size(); ++i) {
            if (model_.library && int(i) != current_) continue;
            auto& part = model_.parts[i];
            auto& data = model_.library ? model_.parts.front().data : part.data;
            meshes.setSurface({.page=static_cast<unsigned short>(i), .material=&part.paint},{},0xffffff);
            auto status = meshes.draw(pose,data.vertices.data(),data.vertices.size(),data.indices.data(),
                                      data.indices.size(),0xffffff,false,false,light);
            meshes.setSurface({}, {}, 0xffffff);
            if (!status) return status;
        }
        tiled_ = meshes.size() >= PreviewTiles::threshold && tiles.begin(box) &&
                 std::ranges::all_of(model_.parts, [&](auto& part) { return tiles.include(runtime,&part.paint); });
        if (tiled_) {
            if (auto status = meshes.submit(tiles); !status) return status;
        } else {
            tiles.clear();
            if (auto status = meshes.submit(projection_); !status) return status;
        }
        zoom_ = zoom;
        width_ = box.w;
        height_ = box.h;
        dirty_ = false;
        return {};
    }
  public:
    Status primitive(std::string_view shape, const Material& paint) {
        PreviewModel model;
        model.library = true;
        model.parts.emplace_back();
        auto& part = model.parts.front();
        if (auto s = Alpha::Engine::detail::primitives::generate(part.data, shape, 24, 20000); !s) return s;
        part.paint = paint;
        model.radius = shape == "cube" ? .8660254f : .5f;
        model_ = std::move(model);
        current_ = 0;
        dirty_ = true;
        return {};
    }
    void paint(const Material& value) {
        if (!model_.parts.empty()) {
            model_.parts.front().paint = value;
            invalidate();
        }
    }
    void reset() {
        pitch_ = -20;
        yaw_ = 35;
        dirty_ = true;
    }
    void rotate(float dx, float dy) {
        yaw_ = std::remainder(yaw_ + dx*.45f,360.f);
        pitch_ = std::clamp(pitch_ - dy*.45f,-89.f,89.f);
        dirty_ |= dx != 0 || dy != 0;
    }
    void invalidate() { dirty_ = true; }
    Status open(const Path& file, const Path& assets, const std::string& key, const std::string& ext) {
        auto source = PreviewModel::read(file,assets,key,ext);
        if (!source) return fail(source.error());
        model_ = std::move(*source);
        current_ = 0;
        dirty_ = true;
        return {};
    }
    Status draw(Runtime& runtime, const auto& box, float zoom, PreviewTiles& tiles) {
        if (box.w <= 0 || box.h <= 0 || !(zoom > 0) || model_.parts.empty()) return fail("Invalid preview");
        auto& frame = runtime.draw();
        if (dirty_ || zoom_ != zoom || width_ != box.w || height_ != box.h)
            if (auto status = project(runtime,box,zoom,tiles); !status) return status;
        if (tiled_) return tiles.present(frame,box);
        styles_.resize(model_.parts.size());
        for (unsigned i = 0; i < model_.parts.size(); ++i)
            if (!model_.library || int(i) == current_) styles_[i] = frame.style(Material(model_.parts[i].paint));
        return frame.batch([&]() -> Status {
            for (const auto& face : projection_.faces) {
                auto point = [&](int i) {
                    auto p = face.points[i];
                    return DrawCommand::Point{short(p.x+box.x),short(p.y+box.y)};
                };
                DrawCommand command{{point(0),point(1),point(2),point(2)},face.color,0,0,0,0,
                                    {.material=styles_[face.part]},face.mapping};
                if (!frame.submit(command)) return fail("Preview exceeds frame budget");
            }
            return {};
        });
    }
    bool library() const { return model_.library; }
    std::size_t triangles() const { return model_.triangles; }
    int count() const { return int(model_.parts.size()); }
    int selected() const { return current_; }
    const auto& part() const { return model_.parts[current_]; }
    const auto& warning() const { return model_.warning; }
    void select(int i) {
        if (i < 0 || i >= count() || current_ == i) return;
        current_ = i;
        dirty_ = true;
    }
};
}
