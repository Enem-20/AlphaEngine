#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/detail/ScriptReflection.hpp>
#include <Alpha/Engine/GameInput.hpp>
#include <Alpha/Engine/Shared.hpp>
#if ALPHA_PACKED_GAME
#include <Alpha/Engine/GameDevice.hpp>
#include <Alpha/Engine/RuntimeResources.hpp>
#endif

namespace Alpha::Engine {

namespace detail {
using ScriptText = SharedKey;
struct ScriptHost {
    unsigned width{}, height{};
    const char* argument = "";
#if ALPHA_PACKED_GAME
    GameDevice* device{};
    SceneResources* cache{};
#endif
};
struct ScriptToken {
    unsigned slot{};
    void* fixed{};
};
template<class T> inline constinit ScriptToken scriptToken{};
}

namespace gameplay {
class ScriptContext {
    struct Object {
        unsigned id;
        const char* name;
        Transform* transform;
        bool active;
        void* data;
        void* (*lookup)(void*, const detail::ScriptToken*);
        template<class T> T* get() const noexcept {
            using C = std::remove_cv_t<T>;
            if constexpr (std::is_same_v<C, Transform>) return transform;
            else return static_cast<T*>(lookup(data, &detail::scriptToken<C>));
        }
    };
    Object object_;
    GameInput input_;
    detail::ScriptHost host_{};
public:
    template<class Source, class... T>
    ScriptContext(Source& object, GameInput input, T*...) :
        object_{object.id(), "", object.template getComponent<Transform>(), true, &object,
            [](void* p, const detail::ScriptToken* token) -> void* {
                auto& obj = *static_cast<Source*>(p);
                if constexpr (requires { obj.component(*token); }) return obj.component(*token);
                void* result = nullptr;
                ((token == &detail::scriptToken<T> && (result = obj.template getComponent<T>())), ...);
                return result;
            }}, input_(input) {
        if constexpr (requires { object.rawName(); }) object_.name = object.rawName();
        if constexpr (requires { object.active(); }) object_.active = object.active();
    }
    template<class Source>
    ScriptContext(Source& object, GameInput input, detail::ScriptHost host) :
        ScriptContext(object, input) { host_ = host; }

#if ALPHA_MEGADRIVE
    void bind(detail::ScriptHost host) noexcept { host_ = host; }
#endif
    const detail::ScriptHost& host() const noexcept { return host_; }
    detail::ScriptText argument() const noexcept { return host_.argument; }
    const Object& gameObject() const noexcept { return object_; }
    Transform& transform() const noexcept { return *object_.transform; }
    GameInput input() const noexcept { return input_; }
    unsigned id() const noexcept { return object_.id; }
    template<class T> T* getComponent() const noexcept { return object_.get<T>(); }
#if ALPHA_PACKED_GAME
    Shared shared() const noexcept { return host_.device ? host_.device->shared() : Shared{}; }
    Settings settings() const noexcept { return host_.device ? host_.device->settings() : Settings(nullptr); }
    GameWindows windows() const noexcept { return host_.device ? host_.device->windows() : GameWindows{}; }
    RuntimeResources resources() const noexcept {
        if (!host_.device || !host_.cache) return {};
        return {*host_.cache, host_.device->jobs()};
    }
#endif
};
}

using FixedScriptContext = gameplay::ScriptContext;

template<class T>
concept FixedScript = detail::scripts::HasLifecycle<T, FixedScriptContext> ||
    requires(T& t) { t.Update(0.f); } || requires(T& t) { t.Start(); } ||
    requires(T& t) { t.Awake(); } || requires(T& t) { t.OnEnable(); } ||
    requires(T& t) { t.OnDisable(); } || requires(T& t) { t.OnDestroy(); } ||
    requires(T& t, FixedScriptContext& c) { t.Update(c, 0.f); } ||
    requires(T& t, FixedScriptContext& c) { t.Start(c); } || requires(T& t, FixedScriptContext& c) { t.Awake(c); } ||
    requires(T& t, FixedScriptContext& c) { t.OnEnable(c); } || requires(T& t, FixedScriptContext& c) { t.OnDisable(c); } ||
    requires(T& t, FixedScriptContext& c) { t.OnDestroy(c); };

namespace detail {
template<FixedScript T>
Status fixedEvent(Event event, T& t, FixedScriptContext& c, float dt) {
    return scripts::dispatch<true>(event, t, c, dt);
}
}
}
