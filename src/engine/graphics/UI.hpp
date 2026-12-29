#pragma once

#include <cstddef>
#include <cstdint>

#if ALPHA_PS1
#  include <Alpha/Engine/detail/RecordReflection.hpp>
namespace Alpha::Engine { using WindowId = std::uint32_t; }
#else
#  include <Alpha/Contracts/Window.hpp>
#  include <Alpha/Engine/detail/Records.hpp>
#endif
#if __has_include(<string>)
#  include <string>
#endif

namespace Alpha::Engine::UI {

inline constexpr bool parseColor(const char* text, std::size_t length, std::uint32_t& rgba) {
    if ((length != 7 && length != 9) || !text || *text != '#') return false;
    std::uint32_t bits = 0;
    for (unsigned i = 1; i < length; ++i) {
        const auto c = text[i];
        if (c >= '0' && c <= '9') bits = bits * 16 + (c - '0');
        else if (c >= 'A' && c <= 'F') bits = bits * 16 + (c - 'A' + 10);
        else if (c >= 'a' && c <= 'f') bits = bits * 16 + (c - 'a' + 10);
        else return false;
    }
    rgba = length == 7 ? (bits << 8) | 255u : bits;
    return true;
}

struct Canvas {
    static constexpr auto type = "Alpha.UI.Canvas.v1";
    WindowId window{};
    float referenceWidth{}, referenceHeight{};
    int order{};
    bool visible = true;
};

struct RectTransform {
    static constexpr auto type = "Alpha.UI.RectTransform.v1";
#if ALPHA_PS1
    unsigned long long parent{};
#else
    std::uint64_t parent{};
#endif
    float anchorX{}, anchorY{}, pivotX{}, pivotY{};
    float x{}, y{}, width{100}, height{32};
    float relativeWidth{}, relativeHeight{};
    bool clipChildren{};
    int order{};
    bool visible = true;
};

struct ColorField {};
inline constexpr ColorField colorField{};

struct FixedImage {
    char texture[64]{};
#if ALPHA_HAS_STATIC_REFLECTION
    [[=colorField]]
#endif
    std::uint32_t color{0xffffffff};
};

struct FixedText {
    char text[64]{};
    float size{10};
#if ALPHA_HAS_STATIC_REFLECTION
    [[=colorField]]
#endif
    std::uint32_t color{0xffffffff};
    char align[7]{"center"};
    bool wrapText{};
};

#if ALPHA_PS1 && !__has_include(<string>)
using Image = FixedImage;
using Text = FixedText;
#else
struct Image {
    static constexpr auto type = "Alpha.UI.Image.v1";
    std::string texture;
#if ALPHA_HAS_STATIC_REFLECTION
    [[=colorField]]
#endif
    std::uint32_t color{0xffffffff};
};

struct Text {
    static constexpr auto type = "Alpha.UI.Text.v1";
    std::string text;
    float size{18};
#if ALPHA_HAS_STATIC_REFLECTION
    [[=colorField]]
#endif
    std::uint32_t color{0xffffffff};
    std::string align{"center"};
    std::string font;
    bool wrapText{};
    // Positive values place one glyph per cell on a pixel-aligned grid.
    // The font size controls the ink independently of the column spacing.
    float cellWidth{};
};
#endif

struct Button {
    static constexpr auto type = "Alpha.UI.Button.v1";
    bool interactable = true;
#if ALPHA_HAS_STATIC_REFLECTION
    [[=colorField]]
#endif
    std::uint32_t normal{0x245cd6ff}, highlight{0x347bffff}, active{0x194499ff}, disabled{0x465065ff};
#if ALPHA_HAS_STATIC_REFLECTION
    [[=transient]]
#endif
    bool hovered{}, pressed{}, focused{}, clicked{};
    static constexpr auto fields(auto& button, auto visit) {
        return visit(button.interactable, button.normal, button.highlight, button.active, button.disabled);
    }
#if !ALPHA_HAS_STATIC_REFLECTION && !ALPHA_PS1
    static auto fields(auto& button) {
        return fields(button, [](auto&... values) { return std::tie(values...); });
    }
#endif
};

struct ProgressBar {
    static constexpr auto type = "Alpha.UI.ProgressBar.v1";
    float value{};
#if ALPHA_HAS_STATIC_REFLECTION
    [[=colorField]]
#endif
    std::uint32_t track{0x283747ff}, fill{0x51d8caff};
};

struct Slider {
    static constexpr auto type = "Alpha.UI.Slider.v1";
    float value{}, step{.05f};
    bool interactable = true;
#if ALPHA_HAS_STATIC_REFLECTION
    [[=colorField]]
#endif
    std::uint32_t track{0x30455bff}, fill{0x51d8caff}, handle{0xffffffff};
};

}
