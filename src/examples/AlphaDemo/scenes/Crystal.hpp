#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/Camera3D.hpp>
#include <Alpha/Engine/Drawable.hpp>
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/MeshRenderer.hpp>
#include <Alpha/Contracts/Transform.hpp>
#include <cstdint>

#if ALPHA_HAS_STATIC_REFLECTION
class Receiver {
public:
    static constexpr auto shader = "shaders/receiver.slang";
    static constexpr auto blend = "opaque";

    Alpha::Engine::Vec3 lightPosition{2.6f, 3.4f, 5.f};
    Alpha::Engine::Vec3 wallColor{.23f, .46f, .69f};
    float softness = .002f;
};
#endif

namespace Demo {
using namespace Alpha::Engine;

inline Status createWall(Runtime& runtime, bool fromLua) {
    auto object = runtime.createObject("Wall");
    if (!object) return fail(object.error());
    auto& wall = **object;
    wall.transform().position.z = -2.f;
    auto quad = wall.addComponent(Drawable{.shape = "quad", .width = 20, .height = 20});
    if (!quad) return fail(quad.error());
#if ALPHA_HAS_STATIC_REFLECTION
    if (fromLua) {
        if (auto material = wall.addComponent<Material>(); !material) return fail(material.error());
        if (auto script = wall.addBehaviour("Lua", "receiver.lua"); !script) return fail(script.error());
    } else {
        if (auto receiver = wall.addComponent<Receiver>(); !receiver) return fail(receiver.error());
    }
    return {};
#else
    auto material = wall.addComponent(Material::shaded(ShaderRef{"shaders/receiver.slang"}));
    if (!material) return fail(material.error());
    (*material)->blend = "opaque";
    if (auto s = (*material)->setVec3("lightPosition", 2.6f, 3.4f, 5); !s) return s;
    if (auto s = (*material)->setVec3("wallColor", .23f, .46f, .69f); !s) return s;
    return (*material)->setFloat("softness", .002f);
#endif
}

inline Result<std::uint64_t> createModelScene(Runtime& runtime, bool shadows, bool fromLua) {
    auto camera = runtime.createObject("Camera");
    if (!camera) return fail(camera.error());
    (*camera)->transform().position.z = 5.f;
    if (auto lens = (*camera)->addComponent<Camera3D>(); !lens) return fail(lens.error());

    auto object = runtime.createObject("Crystal");
    if (!object) return fail(object.error());
    auto& gem = **object;
    gem.transform().rotation = {12.f, 18.f, -13.f};
    auto geometry = gem.addComponent(MeshRenderer{MeshRef{"models/crystal.obj"}});
    if (!geometry) return fail(geometry.error());
    auto material = gem.addComponent(Material::from(MaterialRef{"materials/gem.mat"}));
    if (!material) return fail(material.error());
    if (shadows) {
        if (auto layer = gem.addComponent(RenderLayer{.name = "crystal"}); !layer) return fail(layer.error());
        auto profile = gem.addComponent(GraphicsProfile{.source = "graphics/shadows.json"});
        if (!profile) return fail(profile.error());
        if (auto wall = createWall(runtime, fromLua); !wall) return fail(wall.error());
    }
    return gem.id();
}
}
