#pragma once

#include <Alpha/Engine/UI.hpp>
#include <string_view>

namespace Alpha::Engine::UI {

enum class Anchor {
    TopLeft, Top, TopRight, Left, Center, Right, BottomLeft, Bottom, BottomRight
};

struct PanelStyle {
    Anchor anchor = Anchor::Center;
    float x{}, y{}, width{320}, padding{22}, gap{10};
    std::uint32_t background{0x0b192cf0};
    Canvas canvas;

    static constexpr std::string_view names[]{
            "topLeft", "top", "topRight", "left", "center", "right", "bottomLeft", "bottom", "bottomRight"};

    bool setAnchor(std::string_view value) {
        for (unsigned i = 0; i < 9; ++i) {
            if (names[i] != value) continue;
            anchor = static_cast<Anchor>(i);
            return true;
        }
        return false;
    }

    bool valid() const {
        return __builtin_isfinite(x) && __builtin_isfinite(y) && __builtin_isfinite(width) &&
               __builtin_isfinite(gap) && gap >= 0 && padding >= 0 && width > 2 * padding;
    }
};

class ColumnLayout {
    const PanelStyle& style_;
    float offset_;
    bool populated_{};
public:
    explicit ColumnLayout(const PanelStyle& style) : style_(style), offset_(style.padding) {}

    RectTransform row(std::uint64_t parent, float height) {
        if (populated_) offset_ += style_.gap;
        populated_ = true;
        const auto y = offset_;
        offset_ += height;
        return {.parent=parent, .x=style_.padding, .y=y,
                .width=-2 * style_.padding, .height=height, .relativeWidth=1};
    }

    RectTransform root() const {
        const auto anchor = static_cast<unsigned>(style_.anchor);
        const float x = float(anchor % 3) * .5f, y = float(anchor / 3) * .5f;
        return {.anchorX=x, .anchorY=y, .pivotX=x, .pivotY=y,
                .x=style_.x, .y=style_.y, .width=style_.width, .height=offset_ + style_.padding};
    }
};

}
