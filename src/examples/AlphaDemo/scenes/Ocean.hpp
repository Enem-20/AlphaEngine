#pragma once

#include "../OceanMenu.hpp"
#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/Camera3D.hpp>
#include <Alpha/Engine/Drawable.hpp>
#include <Alpha/Engine/Material.hpp>
#include <cmath>
#include <cstdint>

namespace Demo {
using namespace Alpha::Engine;

inline constexpr auto wavesProfile = "graphics/waves.json";

inline Status createOceanGrid(GameObject& ocean) {
    auto surface = ocean.addComponent<Drawable>();
    if (!surface) return fail(surface.error());
    auto attributes = ocean.addComponent<VertexAttributes>();
    if (!attributes) return fail(attributes.error());

    constexpr std::uint32_t columns = 110, rows = 80;
    auto& grid = **surface;
    grid.vertices.reserve(columns * rows);
    grid.indices.reserve(6 * (columns - 1) * (rows - 1));
    for (std::uint32_t j = 0; j < rows; ++j) {
        const float v = float(j) / (rows - 1);
        const float depth = 1.f + 6.f * v + 15.f * v * v;
        for (std::uint32_t i = 0; i < columns; ++i) {
            const float u = float(i) / (columns - 1);
            const float x = (u - .5f) * 3.2f * (depth + 1.8f);
            grid.vertices.push_back({x, 0, -depth, 0, 1, 0, u, v});
            auto current = (*attributes)->append("current", std::sin(.58f * depth + .36f * x),
                                                 std::cos(.65f * x - .32f * depth));
            if (!current) return current;
            if (!i || !j) continue;
            const auto k = j * columns + i;
            grid.indices.insert(grid.indices.end(), {k - columns - 1, k - columns, k,
                                                     k - columns - 1, k, k - 1});
        }
    }
    return {};
}

inline Result<std::uint64_t> createWaveScene(Runtime& runtime) {
    auto camera = runtime.createObject("Camera");
    if (!camera) return fail(camera.error());
    constexpr Vec3 eye{0.f, 2.4f, 0.f};
    (*camera)->transform().position = eye;
    (*camera)->transform().rotation.x = -31.f;
    auto lens = (*camera)->addComponent(Camera3D{.verticalFov = 47.f});
    if (!lens) return fail(lens.error());

    auto ocean = runtime.createObject("Ocean");
    if (!ocean) return fail(ocean.error());
    auto profile = (*ocean)->addComponent(GraphicsProfile{.source = wavesProfile});
    if (!profile) return fail(profile.error());
    if (auto grid = createOceanGrid(**ocean); !grid) return fail(grid.error());

    auto material = (*ocean)->addComponent(Material::shaded(ShaderRef{"shaders/waves.slang"}));
    if (!material) return fail(material.error());
    auto& water = **material;
    water.blend = "opaque";
    for (std::size_t i = 0; i < OceanMenu::weights.size(); ++i) {
        const auto c = OceanMenu::schemes[0].colors[i];
        if (auto s = water.setRow("palette", i + 1, c.x, c.y, c.z); !s) return fail(s.error());
        if (auto s = water.setRow("weights", i + 1, OceanMenu::weights[i]); !s) return fail(s.error());
    }
    if (auto s = water.setVec3("eye", eye.x, eye.y, eye.z); !s) return fail(s.error());
    if (auto s = water.setFloat("time", 0); !s) return fail(s.error());
    return (*ocean)->id();
}
}
