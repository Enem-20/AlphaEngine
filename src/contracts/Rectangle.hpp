#pragma once

#include <cstdint>

namespace Alpha::Engine {

struct Rectangle {
    static constexpr auto type = "Alpha.Rectangle.v1";
    float width = 32, height = 32;
    std::uint8_t r = 255, g = 255, b = 255, a = 255;
};

}
