#pragma once
#include "Surface.hpp"

namespace Editor::Vcs::diff_style {
constexpr unsigned ink(bool after) { return after ? Palette::success : Palette::error; }

// Interpolate resolved RGB; stay on the same side of the theme's text contrast.
constexpr unsigned mix(unsigned from, unsigned to, unsigned amount) {
    const unsigned bg = 256 - amount;
    return (((from & 0xff00ff) * bg + (to & 0xff00ff) * amount) & 0xff00ff00u) >> 8 |
           (((from & 0xff00) * bg + (to & 0xff00) * amount) & 0xff0000u) >> 8;
}

inline void heading(Surface& ui, Box b, bool after, std::string_view label) {
    const auto color = ink(after);
    ui.rawFill(b, mix(ui.color(Palette::panel), ui.color(color), 28));
    ui.fill({b.x, b.y, 4, b.h}, color);
    ui.text({b.x + 10, b.y, b.w - 14, b.h}, label, color);
}
} // namespace Editor::Vcs::diff_style
