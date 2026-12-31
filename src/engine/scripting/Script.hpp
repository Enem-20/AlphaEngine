#pragma once

#if ALPHA_PACKED_GAME
#include <Alpha/Engine/FixedScript.hpp>

namespace Alpha::Engine {
using gameplay::ScriptContext;
template<class T> concept Script = FixedScript<T>;
}
#else
#include <Alpha/Engine/Module.hpp>
#include <Alpha/Engine/detail/ScriptAccess.hpp>
#include <Alpha/Engine/detail/ScriptReflection.hpp>
#include <Alpha/Engine/Serialization.hpp>
#if ALPHA_DOCUMENT_FORMATS
#  include <Alpha/Engine/Document.hpp>
#endif
#include <array>
#include <concepts>
#include <memory>
#include <new>
#include <string_view>
#include <type_traits>

namespace Alpha::Engine {

class ScriptContext {
    const Host& host_;
    const Object& object_;
    std::string_view argument_;
public:
    ScriptContext(const Host& host, const Object& object, std::string_view argument) noexcept
        : host_(host), object_(object), argument_(argument) {}

    const Host& host() const noexcept { return host_; }
    GameInput input() const noexcept { return object_.stepInput; }
    Shared shared() const noexcept { return host_.shared(); }
    AssetReader resources() const noexcept { return host_.resources(); }
    Windows windows() const noexcept { return host_.windows(); }
    Settings settings() const noexcept { return host_.settings(); }
    const Object& gameObject() const noexcept { return object_; }
    template<class T> [[nodiscard]] T* getComponent() const noexcept {
        using Component = std::remove_cv_t<T>;
        if constexpr (std::same_as<Component, Transform>) return object_.transform;
        else return object_.get<Component>();
    }
    Transform& transform() const noexcept { return *object_.transform; }
    std::string_view argument() const noexcept { return argument_; }
};

namespace detail::scripts {

template<class T> struct Instance {
    const Host& host;
    std::string_view argument;
    const Object* active{};
    T value{};

    ScriptContext context(const Object& object) const noexcept { return {host, object, argument}; }
};

}

template<class T>
concept Script = detail::scripts::HasLifecycle<T, ScriptContext>;

template<Script T> constexpr NativeScript scriptBinding(NativeType type) {
    using Instance = detail::scripts::Instance<T>;
    static_assert(std::is_copy_constructible_v<T> && std::is_nothrow_swappable_v<T>);
    struct Edit {
        NativeScriptStorage token;
        Object object;
        alignas(T) std::byte backup[sizeof(T)];
    };
    static_assert(std::is_standard_layout_v<Edit>);
    return {type,
        [](const NativeScript* binding) noexcept -> NativeScriptStorage* {
            auto* edit = new (std::nothrow) Edit{{binding}, {}, {}};
            return edit ? &edit->token : nullptr;
        },
        [](NativeScriptStorage* token) noexcept { delete reinterpret_cast<Edit*>(token); },
        [](NativeScriptStorage* token, void* state, const Object& object) noexcept {
            auto& instance = *static_cast<Instance*>(state);
            auto& edit = *reinterpret_cast<Edit*>(token);
            edit.object = object;
            std::construct_at(reinterpret_cast<T*>(edit.backup), instance.value);
            instance.active = &edit.object;
        },
        [](NativeScriptStorage* token, void* state, bool commit) noexcept {
            auto& instance = *static_cast<Instance*>(state);
            auto& edit = *reinterpret_cast<Edit*>(token);
            auto* backup = std::launder(reinterpret_cast<T*>(edit.backup));
            instance.active = nullptr;
            if (!commit) {
                using std::swap;
                swap(instance.value, *backup);
            }
            std::destroy_at(backup);
        }};
}

template<Script T> constexpr Behaviour script(const char* type) {
    using Instance = detail::scripts::Instance<T>;
    using detail::scripts::checkpoint;
    static_assert(std::default_initializable<T>, "A script needs an accessible default constructor and destructor");
    Behaviour descriptor{
        type,
        [](const Host* host, const char* argument) noexcept -> void* {
            return new (std::nothrow) Instance{*host, argument};
        },
        [](void* instance) noexcept { delete static_cast<Instance*>(instance); },
        [](void* instance, Object* object, Event event, float dt) noexcept {
            auto& self = *static_cast<Instance*>(instance);
            auto ctx = self.context(*object);
            if (auto status = detail::scripts::dispatch(event, self.value, ctx, dt); !status)
                self.host.reportError(self.host.context, status.error().c_str());
        }
    };
    using State = std::remove_cvref_t<decltype(checkpoint<ScriptContext>(std::declval<T&>()))>;
    if constexpr (!std::is_void_v<State>) {
        descriptor.save = [](void* instance, WriteBytes write, void* context) noexcept {
            const auto bytes = serialize(checkpoint<ScriptContext>(static_cast<Instance*>(instance)->value));
            return bytes && write(context, bytes->data(), bytes->size());
        };
        descriptor.load = [](void* instance, Object*, const char* data, std::size_t size) noexcept {
            auto state = deserialize<State>({data, size});
            if (!state) return false;
            checkpoint<ScriptContext>(static_cast<Instance*>(instance)->value) = std::move(*state);
            return true;
        };
#if ALPHA_DOCUMENT_FORMATS
        descriptor.saveDocument = [](void* instance, WriteBytes write, void* context) noexcept {
            auto value = toValue(checkpoint<ScriptContext>(static_cast<Instance*>(instance)->value));
            if (!value) return false;
            auto result = Json::Codec{}.serialize(*value);
            return result && write(context, result->data(), result->size());
        };
        descriptor.loadDocument = [](void* instance, Object*, const char* data, std::size_t size) noexcept {
            auto result = Json::Codec{}.parse({data, size});
            if (!result) return false;
            auto state = fromValue<State>(*result);
            if (!state) return false;
            checkpoint<ScriptContext>(static_cast<Instance*>(instance)->value) = std::move(*state);
            return true;
        };
#endif
    }
    descriptor.accesses = detail::scriptAccess<T>;
    descriptor.valueType = detail::scriptAccessName<T>();
    return descriptor;
}

}
#endif
