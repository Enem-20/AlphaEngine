#pragma once

#include <Alpha/Engine/GameObject.hpp>
#include <Alpha/Engine/detail/ObjectCreations.hpp>

namespace Alpha::Engine::detail {

// A negative answer rules out a scan. Positive answers still require
// ordinary type checks, including after removal or a hash collision.
constexpr std::uint32_t componentHintKey(std::string_view name) noexcept {
    std::uint32_t hash = 2166136261u;
    for (unsigned char c : name) hash = (hash ^ c) * 16777619u;
    return hash;
}

class ALPHA_API DesktopScene final {
    World* world_;
    [[nodiscard]] bool containsHints(std::uint32_t key) const noexcept;
    [[nodiscard]] Status registerCodec(ComponentCodec);
    void eachObject(void* context, void (*visit)(void*, GameObject&));
public:
    explicit DesktopScene(World& world) noexcept : world_(&world) {}
    template<class T> [[nodiscard]] bool mayHaveComponent() const noexcept {
        using Type = std::remove_cvref_t<T>;
        // Transform lives on the object itself and never passes insertAt.
        if constexpr (std::is_same_v<Type, Transform> || std::is_same_v<Type, GameObject>) return true;
        else if constexpr (requires { typename std::integral_constant<std::uint32_t,
                                       componentHintKey(componentName<Type>())>; }) {
            constexpr auto key = componentHintKey(componentName<Type>());
            return containsHints(key);
        } else return true;
    }
    [[nodiscard]] Status beginGameScope();
    [[nodiscard]] Status endGameScope();
    [[nodiscard]] Status withGameView(bool visible, void* context, bool (*owns)(void*, std::uint64_t), Status (*tick)(void*));
    [[nodiscard]] bool gameViewVisible() const noexcept;
    [[nodiscard]] Result<unsigned> reloadBehaviour(std::string_view language, std::string_view path,
                                                   std::string_view source, float dt);
    [[nodiscard]] Status clearBehaviourSources(std::string_view language, bool pin);
    [[nodiscard]] Result<std::uint64_t> revision() const;
    [[nodiscard]] Result<std::uint64_t> membershipRevision() const;
    using CreationScope = ObjectCreations<std::uint64_t>::Scope;
    [[nodiscard]] Status withObjectRollback(void*, Status (*)(void*), CreationScope);
    [[nodiscard]] ObjectCreations<std::uint64_t>::Owner ownObjects(CreationScope::Storage&, unsigned);
    [[nodiscard]] Result<GameObject*> createObject(std::string name, bool persistent = false);
    GameObject* findObject(std::uint64_t id) const noexcept;
    [[nodiscard]] Status destroyObject(std::uint64_t id);

    template<class... T> [[nodiscard]] Status registerComponents() {
        Status result;
        auto add = [&](ComponentCodec codec) {
            if (result) result = registerCodec(codec);
        };
        (add(componentCodec<T>()), ...);
        return result;
    }

    template<class... T, class F> void each(F&& visit) {
        auto match = [&](T*... components) {
            if ((components && ...)) visit(*components...);
        };
        eachObject(&match, [](void* context, [[maybe_unused]] GameObject& object) {
            if constexpr (sizeof...(T) == 1 && (std::is_same_v<std::remove_cv_t<T>, GameObject> && ...))
                (*static_cast<decltype(match)*>(context))(&object);
            else (*static_cast<decltype(match)*>(context))(object.getComponent<T>()...);
        });
    }
};

}
