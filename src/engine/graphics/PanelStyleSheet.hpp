#pragma once

#include <Alpha/Engine/WidgetStyle.hpp>
#include <Alpha/Json/Json.hpp>
#include <algorithm>
#include <charconv>
#include <map>

namespace Alpha::Engine::UI {
struct PanelStyleSheet {
    static constexpr std::string_view channels[]{"background", "surface", "accent", "hover", "pressed", "text", "border"};
    static constexpr std::string_view properties[]{"color", "normal", "highlighted", "pressed", "selected", "disabled", "spriteFill"};
    std::string_view name;
    const Json::Value* roles{};
    std::map<std::string_view, WidgetStyle, std::less<>> palettes;

    static bool identifier(std::string_view id) {
        return !id.empty() && std::ranges::all_of(id, [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        });
    }
    static bool available(std::string_view id) {
        return identifier(id) && id != "Inherit" && id != "Original" && !widgetStyle(id);
    }
    static bool parseColor(const Json::Value* value, unsigned& color, size_t digits) {
        auto* text = value ? value->getIf<std::string>() : nullptr;
        if (!text || text->size() != digits + 1 || text->front() != '#') return false;
        auto end = text->data() + text->size();
        auto result = std::from_chars(text->data() + 1, end, color, 16);
        return result.ec == std::errc{} && result.ptr == end;
    }
    bool read(const Json::Value& definition) {
        const auto* title = definition.find("name");
        roles = definition.find("roles");
        if (!title || !title->getIf<std::string>() || !roles || !roles->getIf<Json::Object>()) return false;
        name = *title->getIf<std::string>();
        if (!available(name)) return false;
        for (const auto& [role, fields] : *roles->getIf<Json::Object>()) {
            if (!identifier(role) || !fields.getIf<Json::Object>()) return false;
            unsigned rgb{};
            for (const auto& [key, value] : *fields.getIf<Json::Object>())
                if (std::ranges::find(properties, key) == std::end(properties) || !parseColor(&value, rgb, 8)) return false;
        }
        if (auto* entries = definition.find("palettes")) {
            auto* list = entries->getIf<Json::Object>();
            if (!list) return false;
            for (auto& [key, fields] : *list) {
                if (!available(key) || key == name || !fields.getIf<Json::Object>() ||
                    fields.getIf<Json::Object>()->size() != std::size(channels)) return false;
                unsigned c[std::size(channels)]{};
                for (size_t i = 0; i < std::size(channels); ++i)
                    if (!parseColor(fields.find(channels[i]), c[i], 6)) return false;
                palettes.emplace(key, WidgetStyle{key, c[0], c[1], c[2], c[3], c[4], c[5], c[6]});
            }
        }
        return true;
    }
    const WidgetStyle* find(std::string_view key) const {
        auto it = palettes.find(key);
        return it != palettes.end() ? &it->second : widgetStyle(key);
    }
    bool accepts(std::string_view key) const {
        return key.empty() || key == name || key == "Original" || find(key);
    }
    bool select(const Json::Value& document, const Json::Value& node, std::string_view& selected, bool& direct) const {
        const auto* current = &node;
        for (unsigned depth = 0; current && depth <= 32; ++depth) {
            auto field = [&](std::string_view key, std::string_view& out) {
                auto* v = current->find(key);
                if (!v) return true;
                auto* s = v->getIf<std::string>();
                if (s) out = *s;
                return s != nullptr;
            };
            std::string_view scope, style, parent;
            if (!field("scope", scope) || !validScope(scope) || !field("style", style)) return false;
            if (!style.empty() && style != "Inherit") {
                if (!accepts(style)) return false;
                if (appliesTo(scope, depth)) {
                    selected = style;
                    direct = depth == 0;
                    return true;
                }
            }
            if (!field("parent", parent)) return false;
            current = parent.empty() ? nullptr : document.find(parent);
        }
        return true;
    }
};
}
