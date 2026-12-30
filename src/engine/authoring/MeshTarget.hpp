#pragma once

#include "PreviewTiles.hpp"
#include <Alpha/Engine/GameMesh.hpp>

namespace Alpha::Engine::Authoring {
struct TrianglePicker {
    int x, y, hit{-1};
    Status batch(auto&& emit) { return emit(); }
    bool submit(const DrawCommand& triangle) {
        int positive = 0, negative = 0;
        for (int i = 0; i < 3; ++i) {
            auto a = triangle.points[i], b = triangle.points[(i + 1) % 3];
            int edge = (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
            positive += edge > 0;
            negative += edge < 0;
        }
        if (!positive || !negative) hit = int(triangle.color) - 1;
        return true;
    }
};
template<class Direct, class Box>
struct MeshTarget {
    Runtime& runtime;
    GameMeshRenderer& meshes;
    Direct direct;
    Box box;
    PreviewTiles& tiles;
    std::vector<const Material*> paints{};
    bool tiled{};
    bool allowTiles{true};
    Status batch(auto&& emit) {
        tiled = allowTiles && meshes.size() >= PreviewTiles::threshold && tiles.begin(box) &&
                std::ranges::all_of(paints,[&](auto* paint) { return tiles.include(runtime,paint); });
        if (!tiled) {
            tiles.clear();
            return direct.batch(emit);
        }
        if (auto status = emit(); !status) return status;
        return tiles.present(runtime.draw(),box);
    }
    bool submit(const DrawCommand& command) {
        return tiled ? tiles.submit(command) : direct.submit(command);
    }
};
inline Transform meshBounds(const auto& vertices, const Transform& pose, const auto& basis) {
    if (vertices.empty()) return pose;

    auto point = [&](const auto& v) {
        return basis.shift(pose.position, v.x * pose.scale.x, v.y * pose.scale.y,
                           v.z * pose.scale.z);
    };
    auto low = point(vertices.front()), high = low;
    for (const auto& v : vertices) {
        auto q = point(v);
        low = {std::min(q.x, low.x), std::min(q.y, low.y), std::min(q.z, low.z)};
        high = {std::max(q.x, high.x), std::max(q.y, high.y), std::max(q.z, high.z)};
    }
    return Transform{
        .position = {(low.x + high.x) * .5f, (low.y + high.y) * .5f, (low.z + high.z) * .5f},
        .scale = {high.x - low.x, high.y - low.y, high.z - low.z}};
}
}
