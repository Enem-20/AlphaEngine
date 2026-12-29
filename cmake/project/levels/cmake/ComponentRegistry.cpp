#include "ComponentReflection.hpp"
#include <cstring>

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
        if constexpr (std::is_same_v<T, Camera3D>)
            if (object)
                if (auto* lens = object->getComponent<Camera3D>()) value = *lens;
        unsigned matched = 0;
        properties(value, [&](const char* key, auto& field) {
            for (unsigned i = 0; i < spec.size(); ++i) {
                const auto& entry = spec.fields[i];
                if (!entry.matches(key))
                    continue;
                if (setProperty(field, entry))
                    ++matched;
                break;
            }
        });
        if (matched != spec.size()) {
            result = fail("Invalid or duplicate component field");
            return;
        }
        if constexpr (requires { Alpha::Engine::lightFields(value, [](auto,auto&){}); }) {
            if (!value.valid()) {
                result = fail("Invalid 3D lighting parameters. Check RGB, range, cone angles and fractions");
                return;
            }
        }
        if constexpr (requires { Alpha::Engine::audioFields(value, [](auto,auto&){}); }) {
            if (!value.valid()) {
                result = fail("Invalid spatial audio parameters. Check volume, pitch, distance, group and wall dimensions");
                return;
            }
        }
        if constexpr (requires { T::editorFields(value, [](auto&&...) {}); value.valid(); }) {
            if (!value.valid()) {
                result = fail("Invalid simulation component parameters");
                return;
            }
        }
        if constexpr (std::is_same_v<T, Alpha::Engine::Physics::ColliderSize>) {
            if (!value.valid()) {
                result = fail("ColliderSize dimensions must be nonnegative (0 = inherit)");
                return;
            }
        }
        if constexpr (std::is_same_v<T, Alpha::Engine::Physics::CharacterController3D>) {
            if (!value.valid()) {
                result = fail("CharacterController3D requires height >= diameter, 0 < skin < radius, slope in [0, 90) and nonnegative step and snap");
                return;
            }
        }
        if constexpr (std::is_same_v<T, Alpha::Engine::RenderQuality>) {
            if (!value.valid()) {
                result = fail("Invalid RenderQuality. Use 0 or a power of two from 32 to 2048 for shadowSize and 1 to 4 cascades");
                return;
            }
        }
        if constexpr (std::is_same_v<T, MeshLod>) {
            if (!value.valid()) {
                result = fail("MeshLod needs a nonnegative bounds radius and increasing positive distances");
                return;
            }
        }
        if constexpr (std::is_same_v<T, Camera3D>) {
            if (!Camera3D::validFov(value.verticalFov)) {
                result = fail("FOV must be 1 to 179 degrees");
                return;
            }
            if (object)
                if (auto* lens = object->getComponent<Camera3D>()) {
                    *lens = value;
                    return;
                }
        }
        if (object) {
            auto added = object->addComponent(value);
            if (!added) {
                result = fail(added.error());
                return;
            }
            if constexpr (requires { (*added)->onSceneCreate(*object); })
                (*added)->onSceneCreate(*object);
        }
    });
    if (!known)
        return fail("Unknown scene component");
    return result;
}
}
