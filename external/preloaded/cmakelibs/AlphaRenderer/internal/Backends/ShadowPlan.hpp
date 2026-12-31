#pragma once

#include <Alpha/Contracts/Asset.hpp>
#include <Alpha/Contracts/Material.hpp>
#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace Alpha::Engine::Render {

struct VertexStream;
struct ShadowSkin {
    std::shared_ptr<const VertexStream> stream;
    std::vector<float> rows;
    bool operator==(const ShadowSkin&) const = default;
};

// Only masked casters retain a texture. Share the same record between all
// cascades and cube faces, including for casters outside the camera frustum.
struct ShadowMask {
    Asset<Texture> texture;
    MaterialFilter filter;
    std::array<float, 4> uv;
    std::array<float, 2> alpha; // tint, threshold

    bool operator==(const ShadowMask& other) const {
        return texture.version() == other.texture.version() && filter == other.filter &&
               uv == other.uv && alpha == other.alpha;
    }
};

struct ShadowDraw {
    unsigned modelIndex{};
    std::array<float, 4> rowX{}, rowY{}, rowW{}, rowDepth{};
    unsigned mask{}; // one-based, zero for solid geometry
    unsigned skin{}; // one-based, shared by all faces and cascades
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
    std::vector<ShadowMask> masks;
    std::vector<ShadowSkin> skins;
};

}
