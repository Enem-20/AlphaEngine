#pragma once

#include "ModelImport.hpp"
#include "PreviewTiles.hpp"
#include <Alpha/Json/Json.hpp>
#include <Geometry.hpp>

namespace Editor {
class MeshPreview {
    using Path = std::filesystem::path;
    using Buffer = Alpha::Engine::model_source::Buffer;
    struct Part {
        Buffer data;
        Material paint;
        std::string name;
    };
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
    std::vector<Part> parts_;
    Projection projection_;
    GameMeshRenderer meshes_;
    bool tiled_{};
    std::vector<const Material*> styles_;
    Vec3 center_{};
    float radius_{1}, yaw_{35}, pitch_{-20};
    int width_{}, height_{}, current_{};
    bool dirty_{true}, library_{};
    std::size_t triangles_{};
    std::string warning_;
    static float numeric(const Alpha::Json::Value& doc, const char* name) {
        auto* item = doc.find(name);
        if (item) {
            if (auto* n = item->getIf<double>()) return float(*n);
            if (auto* n = item->getIf<std::int64_t>()) return float(*n);
            if (auto* n = item->getIf<std::uint64_t>()) return float(*n);
        }
        return 1.f;
    }
    static Material paint(const ModelImport& data, const std::string& path, const Path& assets) {
        Material value;
        if (path.empty()) return value;
        std::error_code ec;
        if (std::filesystem::is_regular_file(assets / path, ec)) {
            value.source = path;
            return value;
        }
        auto file = std::ranges::find(data.files, path, &ModelImport::File::path);
        if (file != data.files.end()) {
            auto json = Alpha::Json::Codec{}.parse(file->data);
            if (json) {
                value.r = numeric(*json,"r");
                value.g = numeric(*json,"g");
                value.b = numeric(*json,"b");
                value.a = numeric(*json,"a");
            }
        }
        return value;
    }
    Status bounds() {
        Vec3 lo{}, hi{};
        bool first = true;
        for (auto& part : parts_) {
            triangles_ += part.data.indices.size() / 3;
            for (const auto& v : part.data.vertices) {
                if (first) { lo = hi = {v.x,v.y,v.z}; first = false; }
                lo = {std::min(lo.x,v.x),std::min(lo.y,v.y),std::min(lo.z,v.z)};
                hi = {std::max(hi.x,v.x),std::max(hi.y,v.y),std::max(hi.z,v.z)};
            }
        }
        center_ = {(lo.x+hi.x)*.5f,(lo.y+hi.y)*.5f,(lo.z+hi.z)*.5f};
        radius_ = .5f * std::hypot(hi.x-lo.x, hi.y-lo.y, hi.z-lo.z);
        if (!std::isfinite(radius_) || radius_ <= 0) return fail("Invalid model bounds");
        return {};
    }
    Status project(Runtime& runtime, Box box, float zoom, PreviewTiles& tiles) {
        auto& meshes = meshes_;
        using namespace Gameplay::Layout;
        projection_.faces.clear();
        auto pose = Transform{.position={-center_.x/radius_, -center_.y/radius_, -center_.z/radius_},
                              .scale={1/radius_,1/radius_,1/radius_}};
        auto eye = Transform{.rotation={pitch_,-yaw_,0}};
        eye.position = Basis(eye.rotation).world({0,0,3});
        float aspect = float(box.h) / box.w;
        float fov = 2.f * std::atan(.4f * std::max(1.f,aspect) / zoom) / Basis::rad;
        if (auto status = meshes.begin(box.w,box.h,eye,Camera3D{fov}); !status) return status;
        ModelLight light(pose,eye);
        for (unsigned i = 0; i < parts_.size(); ++i) {
            if (library_ && int(i) != current_) continue;
            auto& part = parts_[i];
            auto& data = library_ ? parts_.front().data : part.data;
            meshes.setSurface({.page=static_cast<unsigned short>(i), .material=&part.paint},{},0xffffff);
            auto status = meshes.draw(pose,data.vertices.data(),data.vertices.size(),data.indices.data(),
                                      data.indices.size(),0xffffff,false,false,light);
            meshes.setSurface({}, {}, 0xffffff);
            if (!status) return status;
        }
        tiled_ = meshes.size() >= PreviewTiles::threshold && tiles.begin(box) &&
                 std::ranges::all_of(parts_, [&](auto& part) { return tiles.include(runtime,&part.paint); });
        if (tiled_) {
            if (auto status = meshes.submit(tiles); !status) return status;
        } else {
            tiles.clear();
            if (auto status = meshes.submit(projection_); !status) return status;
        }
        width_ = box.w;
        height_ = box.h;
        dirty_ = false;
        return {};
    }
  public:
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
    Status open(const Path& file, const Path& assets, const std::string& key_, const std::string& ext) {
        library_ = ext == ".mtl" || ext == ".mat";
        auto data = ModelImport::read(file,key_,true);
        if (!data) return fail(data.error());
        warning_ = data->warning;
        if (library_) {
            if (ext == ".mat") data->paints.emplace(file.stem().string(),key_);
            for (const auto& [name, source] : data->paints)
                parts_.push_back({Buffer{},paint(*data,source,assets),name});
            if (parts_.empty()) return fail("Empty material library");
            if (auto status = Alpha::Engine::detail::primitives::generate(parts_.front().data,"sphere",48,20000); !status)
                return status;
        } else {
            for (auto& part : data->parts) {
                if (!part.geometry) return fail("Missing mesh data");
                parts_.push_back({std::move(*part.geometry), paint(*data,part.material,assets), std::move(part.name)});
            }
        }
        return bounds();
    }
    Status draw(Runtime& runtime, Box box, float zoom, PreviewTiles& tiles) {
        auto& frame = runtime.draw();
        if (dirty_ || width_ != box.w || height_ != box.h)
            if (auto status = project(runtime,box,zoom,tiles); !status) return status;
        if (tiled_) return tiles.present(frame,box);
        styles_.resize(parts_.size());
        for (unsigned i = 0; i < parts_.size(); ++i)
            if (!library_ || int(i) == current_) styles_[i] = frame.style(Material(parts_[i].paint));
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
    bool library() const { return library_; }
    void inspector(Surface& ui, int x, int w, auto&& edit) {
        ui.text({x,100,w,24},std::to_string(triangles_)+" triangles");
        if (library_) {
            if (ui.button({x,132,28,24},"<",false,current_>0)) { --current_; dirty_=true; }
            if (ui.button({x+w-28,132,28,24},">",false,current_+1<int(parts_.size()))) { ++current_; dirty_=true; }
            ui.text({x+32,132,w-64,24},parts_[current_].name,0xffffff,true);
            auto source = parts_[current_].paint.source;
            if (ui.button({x,162,w,24},"Edit material",false,!source.empty())) { edit(source); return; }
        } else ui.text({x,128,w,24},std::to_string(parts_.size())+" mesh parts");
        ui.text({x,194,w,24},"Drag to rotate. Wheel to zoom.",0xaaaaaa);
        ui.text({x,222,w,24},warning_,0xe7b361);
    }
};
}
