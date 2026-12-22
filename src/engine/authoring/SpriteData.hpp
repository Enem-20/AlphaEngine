#pragma once
#include <type_traits>
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Json/Json.hpp>
#include <filesystem>
#include <map>
#include <vector>

namespace Alpha::Engine::Authoring {
template<class SpriteClip>
struct SpriteData {
    using SpriteCell = std::remove_cvref_t<decltype(*SpriteClip::frames)>;
    using SpriteSettings = decltype(SpriteClip::settings);
    using SpriteFrames = std::vector<SpriteCell>;
    static constexpr unsigned limit = 4096;
    std::string texture;
    int width{}, height{};
    SpriteSettings settings;
    SpriteFrames frames;
    SpriteClip view() const {
        return {texture.c_str(), width, height, settings, frames.data(), unsigned(frames.size())};
    }
    static std::string metadata(const std::string &key) { return key.substr(0, key.size() - 4) + ".sprite.json"; }
    static Result<std::string> encode(SpriteClip clip) {
        Alpha::Json::Array cells;
        for (unsigned i = 0; i < clip.count; ++i) {
            auto b = clip.frames[i];
            cells.emplace_back(Alpha::Json::Object{{"x", b.x}, {"y", b.y}, {"w", b.w}, {"h", b.h}});
        }
        const auto &s = clip.settings;
        return Alpha::Json::Codec{}.serialize(Alpha::Json::Object{{"texture", std::string(clip.texture)},
                                                                  {"width", clip.width},
                                                                  {"height", clip.height},
                                                                  {"pivotX", s.pivotX},
                                                                  {"pivotY", s.pivotY},
                                                                  {"left", s.left},
                                                                  {"top", s.top},
                                                                  {"right", s.right},
                                                                  {"bottom", s.bottom},
                                                                  {"fps", s.fps},
                                                                  {"loop", s.loop},
                                                                  {"frames", std::move(cells)}});
    }
    static Result<SpriteData> decode(const std::string &bytes) {
        auto doc = decodeDocument(bytes, "json");
        if (!doc) return fail(doc.error());
        auto read = [](const Alpha::Json::Value &obj, const char *name, int &n, int lo = 0, int hi = 65535) {
            auto field = obj.find(name);
            if (!field) return false;
            if (auto i = field->getIf<std::int64_t>(); i && *i >= lo && *i <= hi)
                n = int(*i);
            else if (auto u = field->getIf<std::uint64_t>(); u && *u >= unsigned(lo) && *u <= unsigned(hi))
                n = int(*u);
            else
                return false;
            return true;
        };
        SpriteData data;
        auto &s = data.settings;
        auto *src = doc->find("texture");
        auto *list = doc->find("frames");
        if (!src || !src->getIf<std::string>() || !list || !list->getIf<Alpha::Json::Array>() ||
            !read(*doc, "width", data.width, 1) || !read(*doc, "height", data.height, 1) ||
            !read(*doc, "pivotX", s.pivotX, 0, 1000) || !read(*doc, "pivotY", s.pivotY, 0, 1000) ||
            !read(*doc, "left", s.left) || !read(*doc, "top", s.top) || !read(*doc, "right", s.right) ||
            !read(*doc, "bottom", s.bottom) || !read(*doc, "fps", s.fps, 1, 120) ||
            !read(*doc, "loop", s.loop, 0, 1))
            return fail("Invalid sprite settings");
        data.texture = *src->getIf<std::string>();
        const auto &cells = *list->getIf<Alpha::Json::Array>();
        if (cells.empty() || cells.size() > limit || data.texture.empty() || data.texture.starts_with('/') ||
            data.texture.contains("..") || data.texture.contains('\\') || data.texture.contains(':') ||
            data.texture.contains('\0'))
            return fail("Invalid sprite sheet");
        for (const auto &cell : cells) {
            auto &b = data.frames.emplace_back();
            if (!read(cell, "x", b.x) || !read(cell, "y", b.y) || !read(cell, "w", b.w, 1) ||
                !read(cell, "h", b.h, 1) || b.x + b.w > data.width || b.y + b.h > data.height || !s.fits(b))
                return fail("Invalid sprite frame");
        }
        return data;
    }
};

template<class SpriteClip>
class SpriteLibrary {
    using Data = SpriteData<SpriteClip>;
    struct Entry {
        Data data;
        SpriteClip clip;
    };
    std::map<std::string, Entry> entries_;
    static Result<Data> load(const std::filesystem::path &root, const std::string &key) {
        auto file = root / Data::metadata(key);
        std::error_code ec;
        if (!std::filesystem::exists(file, ec) && !ec) return Data{};
        auto bytes = readDocumentFile(file);
        if (!bytes) return fail(bytes.error());
        auto parsed = Data::decode(*bytes);
        if (!parsed) return fail(parsed.error());
        auto material = readDocumentFile(root / key);
        if (!material) return fail(material.error());
        auto json = decodeDocument(*material, "json");
        if (!json) return fail(json.error());
        auto *texture = json->find("texture");
        if (!texture || !texture->getIf<std::string>() || *texture->getIf<std::string>() != parsed->texture)
            return fail("Sprite and material textures differ");
        return parsed;
    }

  public:
    void clear() { entries_.clear(); }
    Result<const SpriteClip *> find(const std::filesystem::path &root, const std::string &key) {
        if (!key.starts_with("materials/sprites/") || !key.ends_with(".mat") || key.contains("..")) return nullptr;
        auto [it, first] = entries_.try_emplace(key);
        auto &entry = it->second;
        if (first) {
            auto parsed = load(root, key);
            if (!parsed) return fail(key + ": " + parsed.error());
            entry.data = std::move(*parsed);
            entry.clip = entry.data.view();
        }
        return entry.clip.count ? &entry.clip : nullptr;
    }
};
}
