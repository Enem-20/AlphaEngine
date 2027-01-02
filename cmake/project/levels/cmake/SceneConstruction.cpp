#include "Scenes.hpp"
#if !ALPHA_PS1 || ALPHA_SCENE_MESH_TINT
#include <Alpha/Engine/MeshTint.hpp>
#endif

namespace Gameplay {
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
Alpha::Engine::Status Scenes::Instance::ReplicaHooks::attach(Object& object, Object* parent, bool restoring) {
    using namespace Alpha::Engine;
    const auto* metadata = object.getComponent<Net::NetworkReplica>();
    const unsigned slot = metadata ? scene.replicas.index(level, metadata->sourceId) : ~0u;
    if (slot >= level.count || !scene.ids[slot]) return fail("Unknown local network template");
    const auto& placement = level.objects[slot];
    if ((placement.parent >= 0) != bool(parent)) return fail("Invalid replica parent");
    auto* prototype = runtime.findObject(scene.ids[slot]);
    if (!prototype) return fail("Missing network template");
    const bool follows = parent && Layout::canvasSpace(placement.role) ==
                                  Layout::canvasSpace(level.objects[placement.parent].role);
    scene.replicas.add(slot, object.id(), parent, prototype->getComponent<NetworkTransform>(), follows);
    ++revision;
    for (unsigned i = 0; i < placement.componentCount; ++i) {
        const auto& part = placement.components[i];
        const std::string_view type = part.name();
        // Saved behaviours already belong to the restored ECS object.
        if (!restoring && type.starts_with("Lua/"))
            if (auto s = Layout::configure(part, &object); !s) return s;
#if ALPHA_SCENE_UI
        if (type.starts_with("UI/"))
            if (auto s = scene.ui.mount(runtime, object.id(), part); !s) return s;
#endif
    }
    return {};
}

void Scenes::Instance::ReplicaHooks::removing(Object& object) {
    scene.replicas.remove(object.id());
#if ALPHA_SCENE_UI
    std::erase_if(scene.ui.screens, [&](const auto& screen) { return screen.owner == object.id(); });
#endif
    ++revision;
}
#endif

Alpha::Engine::Status Scenes::Instance::spawn(Runtime& runtime, const Layout::Placement& placement,
                                             unsigned slot, bool defaults) {
    auto object = runtime.createPersistentObject(placement.name);
    if (!object)
        return Alpha::Engine::fail(object.error());
    const auto id = (*object)->id();
#if ALPHA_WORLD_OBJECTS
    if (slot != ~0u) {
        ids[slot] = id;
        if (!defaults) return {};
    } else
#endif
    {
#if ALPHA_EDITOR
        ids.push_back(id);
        ++size;
#else
        ids[size++] = id;
#endif
    }
    (*object)->transform() = placement.transform();
    if (placement.role == Layout::Role::Camera) {
        auto lens = (*object)->addComponent(
            Alpha::Engine::Camera3D{.verticalFov = placement.rectangle.width});
        if (!lens)
            return Alpha::Engine::fail(lens.error());
    }
    if (placement.role == Layout::Role::Model) {
        if (!placement.model || !*placement.model) return Alpha::Engine::fail("Missing model path");
        Alpha::Engine::MeshRenderer renderer;
        renderer.model.path = placement.model;
        auto added = (*object)->addComponent(renderer);
        if (!added) return Alpha::Engine::fail(added.error());
#if !ALPHA_PS1 || ALPHA_SCENE_MESH_TINT
        if (const auto rgb = placement.rgb(); rgb != 0xffffff) {
            auto tint = (*object)->addComponent(Alpha::Engine::MeshTint{rgb});
            if (!tint) return Alpha::Engine::fail(tint.error());
        }
#endif
    }
    if (placement.role == Layout::Role::Rectangle) {
        auto shape = placement.rectangle;
#if ALPHA_EDITOR || ALPHA_SCENE_SPRITES
        if (placement.clip) {
            sprites = true;
            shape.a = 0;
        }
#endif
        auto rectangle = (*object)->addComponent(shape);
        if (!rectangle)
            return Alpha::Engine::fail(rectangle.error());
    }
    if (placement.role == Layout::Role::Cube || placement.role == Layout::Role::Pyramid) {
        auto added = (*object)->addComponent(placement.primitive());
        if (!added) return Alpha::Engine::fail(added.error());
    }
#if !ALPHA_PS1 || ALPHA_SCENE_MULTI_RENDERER
    if (const auto& part = placement.secondary) {
        using Shape = Layout::Primitive3D::Shape;
        auto surface = (*object)->addComponent(Layout::PrimitiveMaterial{});
        if (!surface) return Alpha::Engine::fail(surface.error());
        (*surface)->scale = placement.relativeSize();
        if (part.material) (*surface)->value.source = part.material;
        auto shape = part.shape == Layout::Role::Pyramid ? Shape::Pyramid : Shape::Cube;
        auto primitive = (*object)->addComponent(Layout::Primitive3D{shape, part.color});
        if (!primitive) return Alpha::Engine::fail(primitive.error());
    }
#endif
    if (placement.material && *placement.material) {
        Alpha::Engine::Material paint;
        paint.source = placement.material;
        auto added = (*object)->addComponent(paint);
        if (!added)
            return Alpha::Engine::fail(added.error());
    }
    for (unsigned i = 0; i < placement.componentCount; ++i) {
        const auto& component = placement.components[i];
#if ALPHA_EDITOR
        if (component.type == "Primitive3D" && placement.secondary) continue;
#endif
#if ALPHA_EDITOR || ALPHA_SCENE_NETWORK
        if (replicas.prototype(slot == ~0u ? size - 1 : slot)) {
            const std::string_view type = component.name();
            if (type.starts_with("Lua/") || type.starts_with("UI/")) {
                if (auto status = Layout::configure(component, nullptr); !status) return status;
                continue;
            }
        }
#endif
        if (auto status = Layout::configure(component, *object); !status)
            return status;
#if ALPHA_SCENE_UI
        if (!std::strncmp(component.name(), "UI/", 3))
            if (auto status = ui.mount(runtime, id, component); !status)
                return status;
#endif
    }
    return {};
}
}
