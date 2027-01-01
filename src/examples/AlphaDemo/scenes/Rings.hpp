#pragma once

#include "../Orbit.hpp"
#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/Drawable.hpp>
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Contracts/Rectangle.hpp>
#include <array>
#include <cstdint>
#include <numbers>

#if ALPHA_HAS_STATIC_REFLECTION
struct Glow {
    std::array<float, 3> glowColor{1.f, .88f, .65f};
    float strength = .8f;
};

struct Shimmer {
    float phase = 0.f;
    float tilt = .45f;
};
#endif

namespace Demo {
using namespace Alpha::Engine;

inline Status createRing(Runtime& runtime, int layer, const Rectangle& shape) {
    const int count = 36 + layer * 24;
    const float speed = (layer % 2 ? -1.f : 1.f) / (layer + 1);
    const float radius = 90.f + 48.f * layer;
    for (int i = 0; i < count; ++i) {
        const float angle = 2 * std::numbers::pi_v<float> * i / count;
        auto marker = runtime.createObject("Marker");
        if (!marker) return fail(marker.error());
        if (auto rect = (*marker)->addComponent(shape); !rect) return fail(rect.error());
        if (auto orbit = (*marker)->addComponent(Orbit{angle, radius, speed}); !orbit) return fail(orbit.error());
        if (auto motion = (*marker)->addBehaviour("OrbitMotion"); !motion) return fail(motion.error());
    }
    return {};
}

inline Result<std::uint64_t> createScene(Runtime& runtime, const Config& config, bool luaMove) {
    constexpr std::array rings{
        Rectangle{24, 6, 250, 177, 82},
        Rectangle{13, 5, 245, 112, 95},
        Rectangle{32, 4, 69, 216, 208},
        Rectangle{12, 4, 88, 153, 249},
        Rectangle{5, 5, 146, 202, 255}
    };
    for (int layer = 0; layer < static_cast<int>(rings.size()); ++layer) {
        if (auto ring = createRing(runtime, layer, rings[layer]); !ring) return fail(ring.error());
    }

    auto object = runtime.createObject("Center");
    if (!object) return fail(object.error());
    auto& center = **object;
    center.transform().position = {config.width * .5f, config.height * .5f, 1};
    auto shape = center.addComponent(Drawable{.space = "screen", .shape = "quad", .width = 52, .height = 52});
    if (!shape) return fail(shape.error());
    if (auto layer = center.addComponent(RenderLayer{.name = "center"}); !layer) return fail(layer.error());
#if ALPHA_HAS_STATIC_REFLECTION
    if (auto glow = center.addComponent<Glow>(); !glow) return fail(glow.error());
    if (auto shimmer = center.addComponent<Shimmer>(); !shimmer) return fail(shimmer.error());
#else
    auto material = center.addComponent(Material::from(MaterialRef{"materials/crystal.mat"}));
    if (!material) return fail(material.error());
#endif
    auto move = luaMove ? center.addBehaviour("Lua", "move.lua") : center.addBehaviour("Move");
    if (!move) return fail(move.error());
    if constexpr (Game::hasLua) {
#if ALPHA_HAS_STATIC_REFLECTION
        if (auto light = center.addBehaviour("Lua", "shimmer.lua"); !light) return fail(light.error());
#endif
#if ALPHA_DOCUMENT_FORMATS
        if (!config.headless) {
            if (auto controls = center.addBehaviour("Lua", "controls.lua"); !controls) return fail(controls.error());
        }
#endif
    }
    return center.id();
}
}
