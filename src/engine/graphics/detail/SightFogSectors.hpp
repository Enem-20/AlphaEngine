#pragma once

#include <array>
#include <cstdint>

namespace Alpha::Engine::detail {
struct SightFogSectors {
    static constexpr unsigned capacity = 64, quadrants = 4;
    struct Range {
        unsigned start, diagonal, end;
    };
    std::array<Range, quadrants> ranges;
    std::array<std::uint8_t, capacity - quadrants> indices;
    unsigned count{};

    bool partition(const auto& boxes) {
        count = 0;
        if (boxes.size() < 4 || boxes.size() > indices.size()) return false;
        for (unsigned q = 0; q < quadrants; ++q) {
            auto& range = ranges[q];
            range.start = count;
            for (unsigned axis = 0; axis < 2; ++axis) {
                if (axis) range.diagonal = count;
                for (unsigned i = 0; i < boxes.size(); ++i) {
                    const auto& box = boxes[i];
                    const float farX = q & 1 ? -box.low.x : box.high.x;
                    const float farY = q & 2 ? -box.low.y : box.high.y;
                    if (farX < 0 || farY < 0) continue;
                    const float nearX = q & 1 ? -box.high.x : box.low.x;
                    const float nearY = q & 2 ? -box.high.y : box.low.y;
                    if (axis ? farY < nearX : farX < nearY) continue;
                    if (count == indices.size()) return false;
                    indices[count++] = static_cast<std::uint8_t>(i);
                }
            }
            range.end = count;
        }
        return true;
    }
};
}
