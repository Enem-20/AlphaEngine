#pragma once
#include <Alpha/Json/Json.hpp>
#include <Alpha/Engine/Authoring/NetworkTemplates.hpp>
#include "Graphics.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <stdexcept>
#include <string>

namespace Scene2D {
namespace fs = std::filesystem;
using Alpha::Json::Value;
using Alpha::Json::Array;

inline void require(bool valid, const std::string& why) {
    if (!valid) throw std::runtime_error(why);
}

inline double number(const Value& v) {
    if (auto* i = v.getIf<std::int64_t>()) return double(*i);
    if (auto* f = v.getIf<double>(); f && std::isfinite(*f)) return *f;
    if (auto* b = v.getIf<bool>()) return *b;
    throw std::runtime_error("Expected a finite number");
}

inline double get(const Value& v, std::string_view key, double fallback = 0) {
    auto* item = v.find(key);
    return item ? number(*item) : fallback;
}

inline std::string text(const Value& v, std::string_view key, std::string fallback = {}) {
    auto* item = v.find(key);
    if (!item) return fallback;
    auto* value = item->getIf<std::string>();
    require(value, "Expected string for " + std::string(key));
    return *value;
}

inline const Array& list(const Value& v, const char* key) {
    auto* item = v.find(key);
    auto* values = item ? item->getIf<Array>() : nullptr;
    require(values, std::string("Expected array for ") + key);
    return *values;
}

inline int pixel(double n) {
    require(std::isfinite(n) && std::abs(n) <= 32767, "Pixel coordinate out of range");
    return int(std::round(n));
}

inline Color tint(const std::string& s) {
    unsigned rgb{};
    require(s.size() == 7 && s[0] == '#', "Expected #rrggbb");
    auto end = s.data() + 7;
    auto result = std::from_chars(s.data() + 1, end, rgb, 16);
    require(result.ec == std::errc{} && result.ptr == end, "Invalid color " + s);
    using U8 = unsigned char;
    return {U8(rgb >> 16), U8(rgb >> 8), U8(rgb), 255};
}

// Source objects store editor coordinates. Component fields are deliberately
// interpreted by the adapter, never by a platform-specific runtime parser.
struct Object {
    const Value& data;
    unsigned id;
    double x, y, width, height;
    const Value* component(std::string_view name) const {
        if (data.find("components"))
            for (const auto& c : list(data, "components"))
                if (text(c, "type") == name) return &c;
        return nullptr;
    }
    double field(std::string_view type, std::string_view key, double fallback = 0) const {
        if (const auto* c = component(type); c && c->find("fields"))
            for (const auto& field : list(*c, "fields"))
                if (text(field, "name") == key) return get(field, "value", fallback);
        return fallback;
    }
};

inline std::string contents(const fs::path& path) {
    auto size = fs::file_size(path);
    require(size <= 16 * 1024 * 1024, "JSON exceeds 16 MiB");
    std::string bytes(size, '\0');
    auto file = std::fopen(path.string().c_str(), "rb");
    require(file, "Cannot open " + path.string());
    auto read = std::fread(bytes.data(), 1, bytes.size(), file);
    std::fclose(file);
    require(read == size, "Short read from " + path.string());
    return bytes;
}

inline Value parse(const fs::path& file) {
    auto result = Alpha::Json::Codec{}.parse(contents(file));
    if (!result) throw std::runtime_error(file.string() + ": " + result.error());
    require(result->getIf<Alpha::Json::Object>(), "Expected JSON object in " + file.string());
    return std::move(*result);
}

class Assets {
    fs::path root;
    std::map<fs::path, Value> materials;
    std::map<fs::path, Image> images;
    fs::path resolve(const std::string& relative) {
        fs::path ref(relative);
        require(!relative.empty() && !ref.has_root_path(), "Expected a relative asset path");
        auto path = fs::canonical(root / ref);
        auto tail = path.lexically_relative(root);
        require(!tail.empty() && *tail.begin() != ".." && fs::is_regular_file(path),
                "Asset is outside root or unavailable: " + relative);
        inputs.insert(path);
        return path;
    }
public:
    std::set<fs::path> inputs;
    explicit Assets(const fs::path& directory) : root(fs::canonical(directory)) {}
    const Value& material(const std::string& name) {
        static const Value empty;
        if (name.empty()) return empty;
        auto path = resolve(name);
        if (auto it = materials.find(path); it != materials.end()) return it->second;
        return materials.emplace(path, parse(path)).first->second;
    }
    const Image& texture(const Value& material) {
        static const Image white(1, 1, {255, 255, 255, 255});
        auto name = text(material, "texture");
        if (name.empty()) return white;
        auto path = resolve(name);
        if (auto it = images.find(path); it != images.end()) return it->second;
        return images.emplace(path, loadPng(path)).first->second;
    }
};

// Flatten the editor's component representation for both built-in and
// project adapters. Keep all source components available to the importer.
inline void readPlacement(Value& item) {
    if (!item.find("components")) return;
    auto& data = *item.getIf<Alpha::Json::Object>();
    bool transform{}, renderer{};
    const bool legacy = item.find("role");
    for (const auto& part : list(item, "components")) {
        const auto type = text(part, "type");
        require(type != "Transform3D" && type != "MeshRenderer" && type != "Primitive3D",
                "A Mega Drive scene requires a 2D transform: " + text(item, "name"));
        if (type != "Transform2D" && type != "Rectangle") continue;
        const bool pose = type == "Transform2D";
        require(!legacy && !(pose ? transform : renderer), "Duplicate or mixed placement: " + type);
        (pose ? transform : renderer) = true;
        if (!pose) data["material"] = text(part, "material");
        std::set<std::string> names;
        for (const auto& field : list(part, "fields")) {
            auto key = text(field, "name");
            auto* value = field.find("value");
            const bool known = pose ? key == "x" || key == "y" || key == "rz"
                                    : key == "width" || key == "height" || key == "color";
            require(known && value && names.insert(key).second, "Invalid " + type + " field: " + key);
            data[key] = *value;
        }
    }
    if (transform || renderer) {
        require(transform, "Rectangle requires Transform2D");
        data["role"] = std::string(renderer ? "Rectangle" : "Empty2D");
    }
}

struct Scene {
    Value data;
    std::vector<Object> objects;
    int offsetX, offsetY;
    explicit Scene(const fs::path& path) : data(parse(path)) {
        auto width = pixel(get(data, "canvasWidth", 320));
        auto height = pixel(get(data, "canvasHeight", 224));
        require(width > 0 && height > 0, "Invalid scene dimensions");
        offsetX = (320 - width) / 2;
        offsetY = (224 - height) / 2;
        std::set<unsigned> ids;
        require(data.find("objects") && data.find("objects")->getIf<Array>(), "Expected array for objects");
        auto& placements = *data.getIf<Alpha::Json::Object>()->at("objects").getIf<Array>();
        const auto templates = Alpha::Engine::Authoring::networkTemplates(placements);
        for (std::size_t i = 0; i < placements.size(); ++i) {
            auto& item = placements[i];
            auto id = get(item, "id");
            require(id >= 1 && id <= 0xffffffffu && id == std::floor(id) && ids.insert(unsigned(id)).second,
                    "Missing, invalid or duplicate scene object id");
            if (templates[i] || !get(item, "active", 1)) continue;
            readPlacement(item);
            objects.push_back({item, unsigned(id), get(item, "x"), get(item, "y"),
                               get(item, "width", 1) * get(item, "scaleX", 1),
                               get(item, "height", 1) * get(item, "scaleY", 1)});
        }
    }
};
}
