#pragma once

#include <cstddef>
#include <cstdint>

namespace Alpha::Engine::detail {
struct DiscLocation {
    static constexpr char symbol[] = "alpha_ps1_archive";
    static constexpr unsigned sectorBytes = 2048;
    static constexpr unsigned checksumOffset = sectorBytes - sizeof(std::uint32_t);
    static constexpr unsigned sectorLimit = 100 * 60 * 75;
    std::uint32_t sector, bytes, headerCrc;

    constexpr bool valid() const {
        return sector && sector < sectorLimit && bytes && bytes <= 0x7fffffffu && !(bytes % sectorBytes);
    }
};
static_assert(sizeof(DiscLocation) == 12 && offsetof(DiscLocation, sector) == 0 &&
              offsetof(DiscLocation, bytes) == 4 && offsetof(DiscLocation, headerCrc) == 8);
}
