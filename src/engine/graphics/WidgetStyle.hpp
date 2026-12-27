#pragma once

#include <Alpha/Engine/UIGroup.hpp>
#include <string_view>

namespace Alpha::Engine::UI {
inline constexpr bool validScope(std::string_view scope) {
    return scope.empty() || scope == "Self" || scope == "Subtree" || scope == "Children" || scope == "Descendants";
}

inline constexpr bool appliesTo(std::string_view scope, unsigned distance) {
    if (scope.empty() || scope == "Self") return distance == 0;
    if (scope == "Children") return distance == 1;
    return scope == "Subtree" || (scope == "Descendants" && distance != 0);
}

struct WidgetStyle {
    std::string_view name;
    unsigned background, surface, accent, hover, pressed, text, border;

    static constexpr unsigned tint(unsigned original, unsigned rgb) {
        return (rgb << 8) | (original & 255);
    }

    constexpr void apply(Button& button) const {
        button.normal = tint(button.normal, accent);
        button.highlight = tint(button.highlight, hover);
        button.active = tint(button.active, pressed);
        button.disabled = tint(button.disabled, surface);
    }
    constexpr void apply(FixedText& label) const { label.color = tint(label.color, text); }
    constexpr void apply(ProgressBar& bar) const {
        bar.track = tint(bar.track, surface);
        bar.fill = tint(bar.fill, border);
    }
    constexpr void apply(Slider& slider) const {
        slider.track = tint(slider.track, surface);
        slider.fill = tint(slider.fill, border);
        slider.handle = tint(slider.handle, text);
    }
    constexpr void apply(Group& group) const {
        group.background = tint(group.background, background);
        group.headerColor = tint(group.headerColor, surface);
        group.titleColor = tint(group.titleColor, text);
        group.borderColor = tint(group.borderColor, border);
    }
    constexpr void apply(Separator& line) const { line.color = tint(line.color, border); }

    constexpr void panel(auto& item, bool label, bool button) const {
        item.color = tint(item.color, button ? 0xffffff : label ? text : background);
        if (!button) return;
        item.normal = tint(item.normal, accent);
        item.highlighted = tint(item.highlighted, hover);
        if constexpr (requires { item.pressed; item.selected; item.disabled; }) {
            item.pressed = tint(item.pressed, pressed);
            item.selected = tint(item.selected, hover);
            item.disabled = tint(item.disabled, surface);
        }
    }
};

inline constexpr WidgetStyle widgetStyles[]{
    {"Walnut", 0x292624, 0x46403b, 0x794b36, 0x945d42, 0x543c30, 0xeee7df, 0xc99c78},
    {"Graphite", 0x232427, 0x3d3f43, 0x535961, 0x656b74, 0x42464d, 0xededed, 0xb1b7bd},
    {"Slate", 0x20262e, 0x374350, 0x395b76, 0x496e89, 0x30475c, 0xe5ebf1, 0x8daeca},
    {"Pine", 0x202825, 0x37453f, 0x3c6052, 0x507362, 0x304d42, 0xe6eee7, 0x92b69e},
    {"Plum", 0x29242c, 0x483d4c, 0x6c4d69, 0x845f80, 0x513b50, 0xf0e6ee, 0xc39abf}
};

inline constexpr const WidgetStyle* widgetStyle(std::string_view name) {
    for (const auto& style : widgetStyles)
        if (style.name == name) return &style;
    return nullptr;
}

inline constexpr bool styled(std::string_view name, auto&& apply) {
    if (name.empty() || name == "Original") return true;
    const auto* style = widgetStyle(name);
    if (!style) return false;
    apply(*style);
    return true;
}
}
