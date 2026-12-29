#pragma once

#include <Alpha/Contracts/Asset.hpp>
#include <array>
#include <cstdint>
#include <vector>

namespace Alpha::Engine::Render {

struct ShadowDraw {
    unsigned modelIndex{};
    std::array<float, 4> rowX{}, rowY{}, rowW{}, rowDepth{};
};

struct ShadowTile {
    std::uint64_t version{};
    std::vector<ShadowDraw> draws;
};

// Published with the frame. Indices remain valid when the plan moves.
struct ShadowPlan {
    std::uint64_t id{};
    unsigned side{}, columns{}, rows{};
    std::vector<Asset<Model>> models;
    std::vector<ShadowTile> tiles;
};

}
