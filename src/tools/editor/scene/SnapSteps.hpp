#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <span>
#include <string>
#include <string_view>

namespace Editor {
struct SnapSteps {
    struct Step {
        float value;
        std::string_view label;
    };
    static constexpr Step canvas[]{{1, "1px"}, {2, "2px"}, {4, "4px"}, {8, "8px"},
                                   {16, "16px"}, {32, "32px"}, {64, "64px"}, {128, "128px"}};
    static constexpr Step world[]{{.01f, "0.01"}, {.025f, "0.025"}, {.05f, "0.05"}, {.1f, "0.1"},
                                  {.25f, "0.25"}, {.5f, "0.5"}, {1, "1"}, {2, "2"}, {5, "5"}, {10, "10"}};
    static constexpr Step rotation[]{{1, "1deg"}, {5, "5deg"}, {10, "10deg"}, {15, "15deg"},
                                     {30, "30deg"}, {45, "45deg"}, {90, "90deg"}};
    static constexpr Step scale[]{{.01f, "1%"}, {.025f, "2.5%"}, {.05f, "5%"}, {.1f, "10%"},
                                  {.25f, "25%"}, {.5f, "50%"}, {1, "100%"}};

    std::span<const Step> steps;
    std::span<const std::string_view> labels;
    int index;

    template<auto& table> static SnapSteps from(float current) {
        static constexpr auto names = [] {
            std::array<std::string_view, std::size(table)> labels;
            for (unsigned i = 0; i < labels.size(); ++i) labels[i] = table[i].label;
            return labels;
        }();
        const auto it = std::ranges::find(table, current, &Step::value);
        return {table, names, it == std::end(table) ? 0 : int(it - table)};
    }
};

class WorldStepLabels {
    static constexpr auto count = std::size(SnapSteps::world);
    std::array<std::array<char, 24>, count> text_;
    std::array<std::string_view, count> labels_;
    double scale_{};
    std::string alias_;

  public:
    std::span<const std::string_view> get(double scale, std::string_view alias) {
        if (scale == scale_ && alias == alias_) return labels_;
        scale_ = scale;
        alias_ = alias;
        for (unsigned i = 0; i < count; ++i) {
            auto& text = text_[i];
            const auto value = SnapSteps::world[i].value * scale;
            auto [end, error] = std::to_chars(text.data(), text.data() + text.size(), value,
                                               std::chars_format::general, 6);
            if (error == std::errc{} && !alias.empty() && alias.size() + 1 <= std::size_t(text.data() + text.size() - end)) {
                *end++ = ' ';
                end = std::copy(alias.begin(), alias.end(), end);
            }
            labels_[i] = {text.data(), end};
        }
        return labels_;
    }
};
}
