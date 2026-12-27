#include "Scenes.hpp"

namespace Gameplay {
Alpha::Engine::Status Scenes::Instance::spawn(Runtime& runtime, const Layout::Placement& placement) {
    auto object = runtime.createObject(placement.name);
    if (!object)
        return Alpha::Engine::fail(object.error());
    const auto id = (*object)->id();
#if ALPHA_EDITOR
    ids.push_back(id);
    ++size;
#else
    ids[size++] = id;
#endif
    (*object)->transform() = placement.transform();
    if (placement.role == Layout::Role::Camera) {
        auto lens = (*object)->addComponent(
            Alpha::Engine::Camera3D{.verticalFov = placement.rectangle.width});
        if (!lens)
            return Alpha::Engine::fail(lens.error());
    } else if (placement.role == Layout::Role::Model) {
        if (!placement.model || !*placement.model) return Alpha::Engine::fail("Missing model path");
        Alpha::Engine::MeshRenderer renderer;
        renderer.model.path = placement.model;
        auto added = (*object)->addComponent(renderer);
        if (!added) return Alpha::Engine::fail(added.error());
    } else if (placement.role < Layout::Role::Camera) {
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
    if (placement.material && *placement.material) {
        Alpha::Engine::Material paint;
        paint.source = placement.material;
        auto added = (*object)->addComponent(paint);
        if (!added)
            return Alpha::Engine::fail(added.error());
    }
    for (unsigned i = 0; i < placement.componentCount; ++i) {
        const auto& component = placement.components[i];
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
