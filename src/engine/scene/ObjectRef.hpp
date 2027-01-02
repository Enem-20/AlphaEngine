#pragma once

#if ALPHA_EDITOR
#include <string_view>
#endif

namespace Alpha::Engine {
// A source ID in the active scene. Resolve again after a scene change or destruction.
struct ObjectRef {
    unsigned id{};

    constexpr explicit operator bool() const { return id != 0; }
    constexpr bool operator==(const ObjectRef&) const = default;

    auto* get(auto& runtime, const auto& scenes) const {
        return scenes.object(runtime, *this);
    }
};

// Returned by Gameplay::Layout::sceneObject(). Keep this in static constexpr
// storage. A packed scene has immutable positions, while Play can be reordered.
struct StaticObjectRef {
#if ALPHA_EDITOR
    std::string_view scene{};
    unsigned id{};
    constexpr explicit operator bool() const { return id && !scene.empty(); }
#else
    unsigned scene{~0u}, slot{~0u};
    constexpr explicit operator bool() const { return scene != ~0u && slot != ~0u; }
#endif
    auto* get(auto& runtime, const auto& scenes) const {
        return scenes.object(runtime, *this);
    }
};
}
