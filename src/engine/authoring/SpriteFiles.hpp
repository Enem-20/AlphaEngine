#pragma once

#include "SpriteData.hpp"
#include "AssetPlacement.hpp"
#include <cmath>
#include <cstddef>
#include <type_traits>

namespace Alpha::Engine::Authoring {
template<class Clip>
class SpriteFiles {
    using Data = SpriteData<Clip>;
    using SpriteCell = typename Data::SpriteCell;
    using SpriteSettings = typename Data::SpriteSettings;
    using SpriteFrames = typename Data::SpriteFrames;
    using Path = std::filesystem::path;
    std::map<std::string, std::string> saved_;

  public:
    void clear() { saved_.clear(); }
    static Result<std::string> encode(const std::string& texture, int width, int height, SpriteCell b) {
        if (width <= 0 || height <= 0) return fail("Invalid sprite dimensions");
        return Alpha::Json::Codec{}.serialize(Alpha::Json::Object{{"texture", texture},
                                                                  {"filter", "nearest"},
                                                                  {"blend", "alpha"},
                                                                  {"offsetU", double(b.x) / width},
                                                                  {"offsetV", double(b.y) / height},
                                                                  {"scaleU", double(b.w) / width},
                                                                  {"scaleV", double(b.h) / height}});
    }
    template<class Reader = decltype(&readDocumentFile)>
    bool restore(const Path &key, const auto &paint, const std::string &bytes, const Path &assets, Data &data,
                 Reader read = readDocumentFile) {
        auto& [texture,width,height,settings,frames] = data;
        if (width <= 0 || height <= 0) return false;
        if (!key.generic_string().starts_with("materials/sprites/") || key.extension() != ".mat" || paint.texture != texture ||
            !(paint.scaleU > 0 && paint.scaleU <= 1 && paint.scaleV > 0 && paint.scaleV <= 1 &&
              paint.offsetU >= 0 && paint.offsetU < 1 && paint.offsetV >= 0 && paint.offsetV < 1))
            return false;
        SpriteCell b{int(std::lround(paint.offsetU * width)), int(std::lround(paint.offsetV * height)),
                     int(std::lround(paint.scaleU * width)), int(std::lround(paint.scaleV * height))};
        if (b.w <= 0 || b.h <= 0 || b.x + b.w > width || b.y + b.h > height) return false;
        auto encoded = encode(texture, width, height, b);
        if (!encoded || *encoded != bytes) return false;
        auto meta = Data::metadata(key.generic_string());
        std::error_code ec;
        if (!assets.empty() && std::filesystem::exists(assets / meta, ec)) {
            auto raw = read(assets / meta);
            if (!raw) return false;
            auto parsed = Data::decode(*raw);
            if (!parsed || parsed->texture != texture || parsed->width != width || parsed->height != height ||
                parsed->frames.front() != b)
                return false;
            data = std::move(*parsed);
            saved_[meta] = std::move(*raw);
        } else if (ec)
            return false;
        else
            frames = {b};
        saved_[key.generic_string()] = bytes;
        return true;
    }
    template<class Prepare = std::nullptr_t>
    Result<std::string> save(const Path &assets, const Path &build, auto &&dirty, auto &&invalidate,
                             const std::string& name, Clip spec, SpriteFrames cells, Prepare&& prepare = nullptr) {
        if (!spec.count || !spec.frames || !spec.texture || spec.width <= 0 || spec.height <= 0)
            return fail("Invalid sprite clip");
        AssetPlacement placement(assets, build);
        std::map<std::string, std::string> files;
        auto add = [&](const std::string &key, Result<std::string> bytes) -> Status {
            if (!bytes) return fail(bytes.error());
            if (dirty(assets / key)) return fail("Unsaved asset " + key);
            auto old = saved_.find(key);
            if (auto status = placement.add(key, *bytes, false, old == saved_.end() ? nullptr : &old->second);
                !status)
                return status;
            files.emplace(key, std::move(*bytes));
            return {};
        };
        std::string first;
        for (unsigned i = 0; i < (cells.empty() ? 1 : cells.size()); ++i) {
            auto key =
                "materials/sprites/" + name + (cells.empty() ? std::string{} : "_" + std::to_string(i)) + ".mat";
            if (!cells.empty()) {
                spec.frames = &cells[i];
                spec.count = 1;
            }
            if (!i) first = key;
            if (auto status = add(key, encode(spec.texture,spec.width,spec.height,spec.frames[0])); !status) return fail(status.error());
            auto meta = Data::metadata(key);
            std::error_code ec;
            if (spec.count > 1 || spec.settings != SpriteSettings{} || saved_.contains(meta)) {
                if (auto status = add(meta, Data::encode(spec)); !status) return fail(status.error());
            } else if (std::filesystem::exists(assets / meta, ec) || ec)
                return fail("Sprite metadata conflict " + meta);
        }
        // Prepare replacements only after the entire export was validated.
        // Build mirrors, new assets and unchanged files need no permission changes.
        if constexpr (!std::is_null_pointer_v<std::remove_cvref_t<Prepare>>) {
            for (const auto& [key, bytes] : files) {
                auto old = saved_.find(key);
                if (old == saved_.end() || old->second == bytes) continue;
                if (auto status = prepare(assets / key, old->second); !status) return fail(status.error());
            }
        }
        if (auto status = placement.install(invalidate, [](const auto &) -> Status { return {}; }); !status)
            return fail(status.error());
        for (auto &[key, bytes] : files)
            saved_[key] = std::move(bytes);
        return first;
    }
};
}
