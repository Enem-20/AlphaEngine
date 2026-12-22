#pragma once

#include "ModelImport.hpp"
#include <Alpha/Engine/GameMesh.hpp>
#include <Alpha/Json/Json.hpp>
#include <cmath>

namespace Alpha::Engine::Authoring {
struct PreviewModel {
    using Path = std::filesystem::path;
    using Buffer = Alpha::Engine::model_source::Buffer;
    struct Part {
        Buffer data;
        Material paint;
        std::string name;
    };
    std::vector<Part> parts;
    Vec3 center{};
    float radius{1};
    bool library{};
    std::size_t triangles{};
    std::string warning;

  private:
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
        for (auto& part : parts) {
            triangles += part.data.indices.size() / 3;
            for (const auto& v : part.data.vertices) {
                if (first) { lo = hi = {v.x,v.y,v.z}; first = false; }
                lo = {std::min(lo.x,v.x),std::min(lo.y,v.y),std::min(lo.z,v.z)};
                hi = {std::max(hi.x,v.x),std::max(hi.y,v.y),std::max(hi.z,v.z)};
            }
        }
        if (first) return fail("Empty model");
        center = {(lo.x+hi.x)*.5f,(lo.y+hi.y)*.5f,(lo.z+hi.z)*.5f};
        radius = .5f * std::hypot(hi.x-lo.x, hi.y-lo.y, hi.z-lo.z);
        if (!std::isfinite(radius) || radius <= 0) return fail("Invalid model bounds");
        return {};
    }
    Status open(const Path& file, const Path& assets, const std::string& key_, const std::string& ext) {
        library = ext == ".mtl" || ext == ".mat";
        auto data = ModelImport::read(file,key_,true);
        if (!data) return fail(data.error());
        warning = data->warning;
        if (library) {
            if (ext == ".mat") data->paints.emplace(file.stem().string(),key_);
            for (const auto& [name, source] : data->paints)
                parts.push_back({Buffer{},paint(*data,source,assets),name});
            if (parts.empty()) return fail("Empty material library");
            if (auto status = Alpha::Engine::detail::primitives::generate(parts.front().data,"sphere",48,20000); !status)
                return status;
        } else {
            for (auto& part : data->parts) {
                if (!part.geometry) return fail("Missing mesh data");
                parts.push_back({std::move(*part.geometry), paint(*data,part.material,assets), std::move(part.name)});
            }
        }
        return bounds();
    }

  public:
    static Result<PreviewModel> read(const Path& file, const Path& assets, const std::string& key,
                                     const std::string& ext) {
        PreviewModel model;
        if (auto status = model.open(file, assets, key, ext); !status) return fail(status.error());
        return model;
    }
};
}
