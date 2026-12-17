#pragma once

#include <array>
#include <cstdint>

struct Swatch {
    static constexpr auto assetType = "Test.Swatch";
    std::array<std::uint8_t, 4> rgba{0, 0, 0, 255};
};
