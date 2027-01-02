#pragma once
#include <Alpha/Engine/WidgetSchema.hpp>
#include <charconv>
#include <cstdio>

namespace Editor {
class WidgetFields {
  public:
    enum class Kind { Number, Flag, Text, Color };

  private:
    using Schema = UI::WidgetSchema;
    struct Field {
        std::string_view key;
        Kind kind;
        bool own;
        std::string fallback;
    };
    struct Definition {
        std::string_view name;
        std::vector<Field> fields;
    };
    static const auto& definitions() {
        static const auto definitions = [] {
            std::vector<Definition> catalog;
            Schema::eachWidget([&]<class T>(std::string_view name) {
                auto& entry = catalog.emplace_back(name);
                Schema::properties<T>([&]<std::meta::info member> {
                    using Value = Alpha::Engine::binary::FieldType<member>;
                    constexpr auto key = std::meta::identifier_of(member);
                    constexpr auto type = Schema::color(member)          ? Kind::Color
                                          : !std::is_arithmetic_v<Value> ? Kind::Text
                                          : std::is_same_v<Value, bool>  ? Kind::Flag
                                                                         : Kind::Number;
                    constexpr bool own = std::meta::parent_of(member) == ^^T;
                    if (key == "window" || key == "visible") return;
                    auto& field = entry.fields.emplace_back(key, type, own, std::string{});
                    if constexpr (own && (std::is_same_v<T, UI::Group> || std::is_same_v<T, UI::Separator> || UI::Arrangement::accepts(Schema::name<T>()))) {
                        constexpr T defaults{};
                        if constexpr (type == Kind::Color) {
                            char color[10];
                            std::snprintf(color, sizeof(color), "#%08x", unsigned(defaults.[:member:]));
                            field.fallback = color;
                        } else if constexpr (type == Kind::Number) {
                            char number[32];
                            auto end = std::to_chars(number, number + sizeof(number), defaults.[:member:]).ptr;
                            field.fallback.assign(number, end);
                        }
                    }
                });
            });
            return catalog;
        }();
        return definitions;
    }

  public:
    static Kind lookup(std::string_view key, bool named) {
        if (key == "id" || key == "theme" || key == "style" || key == "scope" || key == "screen" || key == "attachTo" ||
            key == "readFrom" || key == "writeTo") return Kind::Text;
        if (named) {
            if (key == "visible") return Kind::Flag;
            if (key == "align") return Kind::Number;
            if (key == "parent" || key == "sprite" || key == "role") return Kind::Text;
        }
        for (auto& entry : definitions())
            for (auto& field : entry.fields)
                if (field.key == key) return field.kind;
        return Kind::Number;
    }

    static const auto& controls() {
        static const auto result = [] {
            std::vector<std::string_view> types;
            UI::GameCanvas::eachType([&]<class T>() {
                if constexpr (Schema::control<T>) types.push_back(Schema::name<T>());
            });
            auto label = std::ranges::find(types, std::string_view("Label"));
            if (label != types.end()) std::rotate(types.begin(), label, label + 1);
            return types;
        }();
        return result;
    }
    static bool supports(std::string_view widget, std::string_view key) {
        for (auto& entry : definitions())
            if (entry.name == widget)
                return std::ranges::find(entry.fields, key, &Field::key) != entry.fields.end();
        return false;
    }
    static bool color(std::string_view key, bool named) { return lookup(key, named) == Kind::Color; }
    static bool flag(std::string_view key, bool named) { return lookup(key, named) == Kind::Flag; }
    static bool text(std::string_view key, bool named) {
        const auto kind = lookup(key, named);
        return kind == Kind::Text || kind == Kind::Color;
    }
    static void each(const auto& source, int id, auto prop) {
        if (source.named()) {
            const auto kind = source.kind(id);
            if (kind == "Group" || kind == "Separator" || UI::Arrangement::accepts(kind)) {
                for (auto key : {"position", "sizeDelta", "pivot", "anchorMin", "anchorMax", "visible"}) prop(key);
                for (auto& type : definitions())
                    if (type.name == kind)
                        for (auto& field : type.fields)
                            if (field.own) prop(std::string(field.key), field.fallback);
                return;
            }
            for (auto key : {"position", "sizeDelta", "pivot", "anchorMin", "anchorMax", "text", "fontSize",
                             "align", "color", "sprite", "spacing", "wrapText", "visible", "padding"})
                prop(key, std::string_view(key) == "color" ? "#ffffffff" : "");
            return;
        }
        auto kind = source.kind(id);
        if (kind == "Text") kind = "Label";
        if (kind == "Image") kind = "Icon";
        const bool managed = source.managed(id);
        const bool wrap = managed && source.kind(source.parent(id)) == "Flow";
        for (auto& type : definitions())
            if (type.name == kind) {
                for (auto& field : type.fields) {
                    auto key = field.key;
                    if (managed && (key == "x" || key == "y" || (!wrap && (key == "width" || key == "relativeWidth")) ||
                                    key.starts_with("anchor") || key.starts_with("pivot")))
                        continue;
                    if (key == "size" && !source.value(id, "fontSize").empty()) key = "fontSize";
                    prop(std::string(key), field.fallback);
                }
                return;
            }
    }
};
}
