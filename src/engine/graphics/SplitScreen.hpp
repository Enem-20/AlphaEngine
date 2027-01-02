#pragma once

#include <Alpha/Engine/Levels/Geometry.hpp>
#include <Alpha/Engine/ObjectRef.hpp>
#include <array>

namespace Alpha::Engine {
struct SplitScreen {
    static constexpr auto type = "Alpha.SplitScreen.v1";
    bool enabled{true};
    unsigned layout{}, firstPlayer{}, secondPlayer{1}, divider{2};
    ObjectRef firstCamera{}, secondCamera{};

    static constexpr void editorFields(auto& value, auto visit) {
        visit("enabled", value.enabled);
        visit("layout", value.layout);
        visit("firstPlayer", value.firstPlayer);
        visit("firstCamera", value.firstCamera);
        visit("secondPlayer", value.secondPlayer);
        visit("secondCamera", value.secondCamera);
        visit("divider", value.divider);
    }
    static constexpr void editorChoices(auto visit) {
        visit("layout", 0, "Auto");
        visit("layout", 1, "Side by side");
        visit("layout", 2, "Top / bottom");
    }
    constexpr bool valid() const { return layout <= 2 && firstPlayer < 8 && secondPlayer < 8; }

    constexpr std::array<Levels::View, 2> views(Levels::View full) const {
        auto a = full, b = full;
        const bool horizontal = layout == 1 || (layout == 0 && full.width >= full.height);
        const auto size = horizontal ? full.width : full.height;
        const auto gap = size < 2 ? 0u : (divider < size - 2 ? divider : size - 2);
        const auto first = (size - gap) / 2;
        const auto second = size - gap - first;
        if (horizontal) {
            a.width = first;
            b.x += int(first + gap);
            b.width = second;
        } else {
            a.height = first;
            b.y += int(first + gap);
            b.height = second;
        }
        return {a, b};
    }
};
}
