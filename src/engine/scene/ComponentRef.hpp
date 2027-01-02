#pragma once

#include <Alpha/Engine/ObjectRef.hpp>
#include <type_traits>

namespace Alpha::Engine {
// A component is unique on its owner. Only the owner's source ID belongs
// in scene data. Re-resolve the ECS column after removal or relocation.
template<class T> requires std::is_class_v<T>
struct ComponentRef {
    using Component = T;
    unsigned id{};

    constexpr explicit operator bool() const { return id != 0; }
    constexpr bool operator==(const ComponentRef&) const = default;
    constexpr ObjectRef owner() const { return {id}; }

    T* get(auto& runtime, const auto& scenes) const {
        auto* target = owner().get(runtime, scenes);
        return target ? target->template getComponent<T>() : nullptr;
    }
};

template<class T> inline constexpr bool isComponentRef = false;
template<class T> inline constexpr bool isComponentRef<ComponentRef<T>> = true;
template<class T> concept SceneReference = std::is_same_v<T, ObjectRef> || isComponentRef<T>;
}
