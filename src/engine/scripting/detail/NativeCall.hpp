#pragma once

#include <Alpha/Engine/detail/NativeValue.hpp>

#if ALPHA_HAS_STATIC_REFLECTION
#include <array>
#include <functional>

namespace Alpha::Engine {
class ScriptContext;
namespace detail::scripts { template<class T> struct Instance; }
}

namespace Alpha::Engine::detail::native {

using std::meta::info;

template<class T> consteval bool inputType() {
    return supported<T>() && !std::is_rvalue_reference_v<T> &&
           (!std::is_reference_v<T> || std::is_const_v<std::remove_reference_t<T>>);
}

template<class F, class... Args>
NativeValue call(F fn, Args&&... args) noexcept {
    if constexpr (std::is_void_v<std::invoke_result_t<F, Args...>>) {
        std::invoke(fn, std::forward<Args>(args)...);
        return {};
    } else {
        return resultValue(std::invoke(fn, std::forward<Args>(args)...));
    }
}

template<info member>
using Owner = [:std::meta::parent_of(member):];

template<info param>
using Parameter = [:std::meta::type_of(param):];

consteval bool takesContext(info member) {
    using namespace std::meta;
    if (is_class_member(member)) return false;
    const auto params = parameters_of(member);
    return !params.empty() && is_same_type(type_of(params.front()), ^^const NativeContext&);
}

consteval bool takesScriptContext(info member) {
    using namespace std::meta;
    if (!is_class_member(member) || is_static_member(member) || is_constructor(member)) return false;
    const auto params = parameters_of(member);
    return !params.empty() && (is_same_type(type_of(params.front()), ^^ScriptContext&) ||
                               is_same_type(type_of(params.front()), ^^const ScriptContext&));
}

consteval auto scriptParameters(info member) {
    auto params = std::meta::parameters_of(member);
    if (takesContext(member) || takesScriptContext(member)) params.erase(params.begin());
    return params;
}

template<class T, bool script>
T* receiver(void* object) noexcept {
    if constexpr (script) return std::addressof(static_cast<scripts::Instance<T>*>(object)->value);
    else return static_cast<T*>(object);
}

template<info member, bool script, class... Args> struct Callable {
    static constexpr bool constructor = std::meta::is_constructor(member);
    static constexpr bool method = !constructor && std::meta::is_class_member(member) &&
                                   !std::meta::is_static_member(member);

    static int score(const NativeValue* args) noexcept {
        const auto rank = scoreArguments<Args...>(args);
        if (rank < 0) return -1;
        return 2 * rank + int(method && std::meta::is_const(member));
    }

    template<std::size_t... I>
    static NativeValue invoke(void* object, const NativeValue* args, std::index_sequence<I...>) noexcept {
        if constexpr (constructor) {
            using T = Owner<member>;
            auto* instance = new (std::nothrow) T(argument<Args>(args[I])...);
            if (!instance) return error("Cannot allocate native object");
            return {.kind = NativeKind::Object, .object = instance,
                    .release = [](void* p) noexcept { delete static_cast<T*>(p); }};
        } else if constexpr (method) {
            if (!object) return error("Missing native object");
            using T = Owner<member>;
            if constexpr (script && takesScriptContext(member)) {
                auto& instance = *static_cast<scripts::Instance<T>*>(object);
                if (!instance.active) return error("Missing script context");
                auto ctx = instance.context(*instance.active);
                return call(&[:member:], std::addressof(instance.value), ctx, argument<Args>(args[I])...);
            } else return call(&[:member:], receiver<T, script>(object), argument<Args>(args[I])...);
        } else if constexpr (takesContext(member)) {
            if (!object) return error("Missing native context");
            return call(&[:member:], *static_cast<const NativeContext*>(object), argument<Args>(args[I])...);
        } else {
            return call(&[:member:], argument<Args>(args[I])...);
        }
    }

    static NativeValue invoke(void* object, const NativeValue* args) noexcept {
        if (score(args) < 0) return error("Invalid native arguments");
        return invoke(object, args, std::index_sequence_for<Args...>{});
    }

    static constexpr NativeFunction describe(const char* name) {
        if constexpr (!(inputType<Args>() && ...)) {
            return {};
        } else if constexpr (constructor) {
            using T = Owner<member>;
            if constexpr (requires(T* p) {
                new (std::nothrow) T(std::declval<std::remove_cvref_t<Args>>()...);
                delete p;
            }) return {"new", NativeOp::Constructor, sizeof...(Args), score, invoke};
            else return {};
        } else {
            using R = [:std::meta::return_type_of(member):];
            if constexpr (!std::is_void_v<Unwrap<R>> && !supported<Unwrap<R>>() && !returnedObject<R>()) return {};
            else {
                constexpr auto op = method ? (isResult<R> ? NativeOp::CheckedMethod : NativeOp::Method) :
                    std::meta::is_static_member(member) ? (isResult<R> ? NativeOp::CheckedStatic : NativeOp::Static) :
                    (isResult<R> ? NativeOp::CheckedFunction : NativeOp::Function);
                constexpr auto concurrency = [] {
                    if constexpr (std::meta::is_class_member(member)) {
                        using T = Owner<member>;
                        if constexpr (requires { std::bool_constant<T::concurrentLuaCalls>{}; })
                            if constexpr (T::concurrentLuaCalls) return NativeConcurrency::Concurrent;
                    }
                    return NativeConcurrency::Automatic;
                }();
                return {name, op, sizeof...(Args), score, invoke, concurrency};
            }
        }
    }
};

template<info member, bool moduleApi = false, bool script = false> constexpr NativeFunction function(const char* name) {
    using namespace std::meta;
    if constexpr (!is_function(member) || is_deleted(member) || is_vararg_function(member) ||
                  is_copy_constructor(member) || is_move_constructor(member) ||
                  (!is_constructor(member) && !has_identifier(member)) ||
                  (is_class_member(member) && (!is_public(member) || is_rvalue_reference_qualified(member))) ||
                  display_string_of(member).contains("consteval ") ||
                  (!moduleApi && takesContext(member)) || (!script && takesScriptContext(member))) {
        return {};
    } else {
        static constexpr auto params = std::define_static_array(scriptParameters(member));
        return [name]<std::size_t... I>(std::index_sequence<I...>) {
            if constexpr ((is_explicit_object_parameter(params[I]) || ...)) return NativeFunction{};
            else return Callable<member, script, Parameter<params[I]>...>::describe(name);
        }(std::make_index_sequence<params.size()>{});
    }
}

}

namespace Alpha::Engine::detail::metadata {

using std::meta::info;

consteval std::string_view valueType(info type) {
    using namespace std::meta;
    type = remove_cvref(type);
    if (is_void_type(type)) return "void";
    if (is_same_type(type, ^^bool)) return "boolean";
    if (is_enum_type(type) || is_integral_type(type)) return "integer";
    if (is_floating_point_type(type)) return "number";
    return "string";
}

consteval void parameters(std::string& out, info member) {
    for (auto arg : native::scriptParameters(member)) {
        out += '\t';
        if (has_identifier(arg)) out += identifier_of(arg);
        out += ':';
        out += valueType(type_of(arg));
    }
}

}
#endif
