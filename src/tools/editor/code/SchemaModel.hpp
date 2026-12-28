#pragma once
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <optional>

namespace Editor::Schema {
using Alpha::Json::Array;
using Alpha::Json::Codec;
using Alpha::Json::Object;
using Alpha::Json::Value;
using View = std::string_view;
using Path = std::filesystem::path;
enum class Format { Other, Widgets, Layout, Scene, Origin };
enum class Kind { Number, Integer, String, Boolean, Color, Flag, Children, Rgba, Style, Pair, Quad, Sprite };

inline Format format(const Path& file) {
    if (file.extension() != ".json") return Format::Other;
    const auto name = file.filename().generic_u8string();
    if (name.ends_with(u8".origin.json")) return Format::Origin;
    if (name.ends_with(u8".ui.json")) return Format::Layout;
    for (auto dir = file.parent_path(); dir.has_relative_path(); dir = dir.parent_path()) {
        auto parent = dir.parent_path().filename();
        if (parent == "assets" && dir.filename() == "scenes") return Format::Scene;
        if ((parent == "src" || parent == "assets") && dir.filename() == "ui") return Format::Widgets;
    }
    return Format::Other;
}

inline const std::string* string(const Value& value, View key) {
    const auto* member = value.find(key);
    return member ? member->getIf<std::string>() : nullptr;
}

inline std::optional<double> number(const Value& value) {
    if (auto n = value.getIf<double>()) return *n;
    if (auto n = value.getIf<std::int64_t>()) return double(*n);
    if (auto n = value.getIf<std::uint64_t>()) return double(*n);
    return {};
}

struct Field {
    Kind kind;
    std::string hint;
    std::optional<double> minimum, maximum;
    std::size_t capacity{};
    bool binding{}, exclusive{};
    Array values;
    std::vector<std::string> suggestions;

    Field(Kind type, View owner, View name) : kind(type) {
        hint = std::string(owner) + "." + std::string(name) + "  ";
        switch (kind) {
            case Kind::Integer: hint += "integer"; break;
            case Kind::Number: hint += "number"; break;
            case Kind::String: hint += "string"; break;
            case Kind::Color: hint += "color #RRGGBB[AA]"; break;
            case Kind::Boolean: hint += "bool"; break;
            case Kind::Flag: hint += "boolean or 0/1"; break;
            case Kind::Children: hint += "array of widgets"; break;
            case Kind::Pair: hint += "float[2]"; break;
            case Kind::Quad: hint += "float[4]"; break;
            case Kind::Rgba: hint += "color #RRGGBBAA"; break;
            case Kind::Style: hint += "style asset path or inline style"; break;
            case Kind::Sprite: hint += "sprite path under ui/"; break;
        }
    }
    void bounds(double low, double high, bool open = false) {
        minimum = low;
        maximum = high;
        exclusive = open;
    }
    bool inRange(double n) const {
        return (!minimum || (exclusive ? n > *minimum : n >= *minimum)) && (!maximum || n <= *maximum);
    }
    void options(std::initializer_list<View> list) {
        for (View entry : list) {
            values.emplace_back(entry);
            if (!entry.empty()) suggestions.emplace_back(entry);
        }
    }
    bool accepts(const Value& value) const;
    Object schema() const;
};

struct Record {
    std::string name;
    std::map<std::string, Field, std::less<>> fields;
    Field& add(View key, Kind kind) {
        return fields.try_emplace(std::string(key), kind, name, key).first->second;
    }
    const Field* field(View key) const {
        auto it = fields.find(key);
        return it == fields.end() ? nullptr : &it->second;
    }
};

using Records = std::map<std::string, Record, std::less<>>;
inline const Record* find(const Records& types, View name) {
    auto it = types.find(name);
    return it == types.end() ? nullptr : &it->second;
}
const Records& widgets();
struct Panels {
    Record root, base;
    Records variants;
    const Record& panel(View type) const {
        auto spec = find(variants, type);
        return spec ? *spec : base;
    }
};
const Panels& panels();
}
