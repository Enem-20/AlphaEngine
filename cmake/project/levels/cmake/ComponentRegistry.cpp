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
