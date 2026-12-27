#pragma once
#include <Alpha/Engine/UI.hpp>

namespace Alpha::Engine::UI {

struct Pixels {
    int x{}, y{}, width{}, height{};

    Pixels intersect(Pixels b) const {
        const int x0 = x > b.x ? x : b.x, y0 = y > b.y ? y : b.y;
        const int x1 = x + width < b.x + b.width ? x + width : b.x + b.width;
        const int y1 = y + height < b.y + b.height ? y + height : b.y + b.height;
        return {x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0};
    }
    bool empty() const { return width <= 0 || height <= 0; }
};

struct Group {
    static constexpr auto type = "Alpha.UI.Group.v1";
    char title[64]{};
    float padding{8}, headerHeight{22}, borderWidth{1}, titleSize{10};
#if ALPHA_HAS_STATIC_REFLECTION
    [[=colorField]]
#endif
    std::uint32_t background{0x202832ff}, borderColor{0x536373ff}, headerColor{0x344352ff}, titleColor{0xffffffff};
};

struct Separator {
    static constexpr auto type = "Alpha.UI.Separator.v1";
    bool vertical{};
    float thickness{1}, inset{};
#if ALPHA_HAS_STATIC_REFLECTION
    [[=colorField]]
#endif
    std::uint32_t color{0x657383ff};
};

namespace decoration {
inline int pixels(float length, float scale, int limit) {
    const float value = length * scale;
    return !(value > 0) ? 0 : value >= limit ? limit : int(value + .5f);
}

inline int stroke(float width, float scale, int limit) {
    const int value = pixels(width, scale, limit);
    return !value && limit > 0 && width > 0 ? 1 : value;
}

inline Pixels line(Pixels area, const Separator& style, float scale = 1) {
    if (area.empty()) return {};
    int& start = style.vertical ? area.y : area.x;
    int& length = style.vertical ? area.height : area.width;
    int& cross = style.vertical ? area.x : area.y;
    int& span = style.vertical ? area.width : area.height;
    const int margin = pixels(style.inset, scale, length / 2);
    start += margin;
    length -= 2 * margin;
    const int width = stroke(style.thickness, scale, span);
    cross += (span - width) / 2;
    span = width;
    return area;
}

struct Frame {
    Pixels outer, header, caption, content;
    int border;

    static Frame layout(Pixels area, const Group& style, bool titled, float scale = 1) {
        if (area.empty()) return {};
        const int span = area.width < area.height ? area.width : area.height;
        const int b = stroke(style.borderWidth, scale, span / 2);
        const int w = area.width - 2 * b, h = area.height - 2 * b;
        const int top = titled ? pixels(style.headerHeight, scale, h) : 0;
        const int dx = pixels(style.padding, scale, w / 2);
        const int dy = pixels(style.padding, scale, (h - top) / 2);
        const int x = area.x + b, y = area.y + b;
        return {area, {x, y, w, top}, {x + dx, y, w - 2 * dx, top},
                {x + dx, y + top + dy, w - 2 * dx, h - top - 2 * dy}, b};
    }

    bool draw(const Group& style, auto&& paint) const {
        auto fill = [&](Pixels r, unsigned color) { return r.empty() || !(color & 255) || paint(r, color); };
        const auto [x, y, w, h] = outer;
        const int b = border;
        return (!b || (fill({x, y, w, b}, style.borderColor) &&
                       fill({x, y + h - b, w, b}, style.borderColor) &&
                       fill({x, y + b, b, h - 2 * b}, style.borderColor) &&
                       fill({x + w - b, y + b, b, h - 2 * b}, style.borderColor))) &&
               fill(header, style.headerColor) &&
               fill({x + b, y + b + header.height, w - 2 * b, h - 2 * b - header.height}, style.background);
    }
};
}
}
