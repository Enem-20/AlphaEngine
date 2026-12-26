#pragma once
#include <Alpha/Engine/WidgetSchema.hpp>

namespace Editor {
class WidgetFields {
    using Schema = UI::WidgetSchema;
    enum class Kind { Number, Flag, Text };
    struct Field {
        std::string_view key;
        Kind kind;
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
                    constexpr auto type = Schema::color(member) || !std::is_arithmetic_v<Value> ? Kind::Text
                                          : std::is_same_v<Value, bool>                         ? Kind::Flag
                                                                                                : Kind::Number;
                    if (key != "window" && key != "visible") entry.fields.push_back({key, type});
                });
            });
            return catalog;
        }();
        return definitions;
    }
    static Kind lookup(std::string_view key, bool named) {
        if (named) {
            if (key == "wrapText" || key == "visible") return Kind::Flag;
            if (key == "parent" || key == "text" || key == "sprite" || key == "color") return Kind::Text;
            return Kind::Number;
        }
        for (auto& entry : definitions())
            for (auto& field : entry.fields)
                if (field.key == key) return field.kind;
        return Kind::Number;
    }

  public:
    static bool flag(std::string_view key, bool named) { return lookup(key, named) == Kind::Flag; }
    static bool text(std::string_view key, bool named) { return lookup(key, named) == Kind::Text; }
    static void each(const auto& source, int id, auto prop) {
        if (source.named()) {
            for (auto key : {"position", "sizeDelta", "pivot", "anchorMin", "anchorMax", "text", "fontSize",
                             "align", "color", "sprite", "spacing", "wrapText", "visible", "padding"})
                prop(key);
            return;
        }
        auto kind = source.kind(id);
        if (kind == "Text") kind = "Label";
        if (kind == "Image") kind = "Icon";
        const bool flow = source.kind(0) == "Column" && id != 0;
        for (auto& type : definitions())
            if (type.name == kind) {
                for (auto& field : type.fields) {
                    auto key = field.key;
                    if (flow && (key == "x" || key == "y" || key == "width" || key.starts_with("anchor") ||
                                 key.starts_with("relative") || key.starts_with("pivot")))
                        continue;
                    if (key == "size" && !source.value(id, "fontSize").empty()) key = "fontSize";
                    prop(std::string(key));
                }
                return;
            }
    }
};
}
