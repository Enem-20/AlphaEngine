#include "Scenes.hpp"

namespace Gameplay::Layout {
Status configure(const Component& spec, GameObject* object) {
    const char* name = spec.name();
    const bool screen = std::strncmp(name, "UI/", 3) == 0;
    if (screen || std::strncmp(name, "Lua/", 4) == 0) {
#if ALPHA_NO_SCENE_LUA
        return fail("Lua is disabled in game.features.cmake");
#else
        const char* path = name + (screen ? 3 : 4);
        auto length = std::strlen(path);
        if (spec.size() || length <= 4 || *path == '/' || std::strstr(path, "..") ||
            std::strpbrk(path, "\\:") ||
            (std::strcmp(path + length - 4, ".lua") &&
             (!screen || length <= 5 || std::strcmp(path + length - 5, ".json"))))
            return fail("Invalid script or UI path");
        if (object && !screen) {
            auto script = object->addBehaviour("Lua", path);
            if (!script)
                return fail(script.error());
        }
        return {};
#endif
    }
    Status result{};
    bool known = false;
    componentTypes([&]<class T>(const char* type) {
        if (std::strcmp(name, type))
            return;
        known = true;
        T value{};
        unsigned matched = 0;
        properties(value, [&](const char* key, auto& field) {
            for (unsigned i = 0; i < spec.size(); ++i) {
                const auto& entry = spec.fields[i];
                if (!entry.matches(key))
                    continue;
                if (assign(field, entry.value))
                    ++matched;
                break;
            }
        });
        if (matched != spec.size()) {
            result = fail("Invalid or duplicate component field");
            return;
        }
        if (object) {
            if constexpr (std::is_same_v<T, Camera3D>) {
                auto* lens = object->getComponent<Camera3D>();
                if (!lens) result = fail("Camera3D requires a camera object");
                else lens->priority = value.priority;
                return;
            }
            auto added = object->addComponent(value);
            if (!added) {
                result = fail(added.error());
                return;
            }
        }
    });
    if (!known)
        return fail("Unknown scene component");
    return result;
}
}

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
