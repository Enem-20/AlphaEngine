#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/detail/RecordReflection.hpp>
#include <Alpha/Contracts/Event.hpp>
#include <type_traits>
#if ALPHA_HAS_STATIC_REFLECTION
#  include <array>
#  include <string_view>
#endif

namespace Alpha::Engine {

namespace detail {

template<class Fn, class... Args>
Status invokeChecked(Fn&& fn, Args&&... args) {
    if constexpr (std::is_void_v<decltype(fn(static_cast<Args&&>(args)...))>) {
        fn(static_cast<Args&&>(args)...);
        return {};
    } else return fn(static_cast<Args&&>(args)...);
}

namespace scripts {

#if ALPHA_HAS_STATIC_REFLECTION
inline constexpr std::array<std::string_view, 6> events{
    "Awake", "OnEnable", "Start", "Update", "OnDisable", "OnDestroy"
};

template<class T, class Context> consteval auto inspect() {
    using namespace std::meta;
    struct Members {
        std::array<info, events.size()> methods{};
        info state{};
    } result;
    if constexpr (!std::is_class_v<T> || !requires { sizeof(T); }) return result;
    for (auto member : members_of(^^T, access_context::unchecked())) {
        if (!has_identifier(member)) continue;
        const auto name = identifier_of(member);
        if (is_nonstatic_data_member(member) && name == "state" &&
            !is_bit_field(member) && !binary::runtimeField(member)) result.state = member;
        if (!is_function(member) || is_static_member(member) || is_deleted(member) ||
            is_rvalue_reference_qualified(member) || is_vararg_function(member)) continue;
        for (std::size_t i = 0; i < events.size(); ++i) {
            if (events[i] != name) continue;
            const auto args = parameters_of(member);
            const bool update = i == static_cast<std::size_t>(Event::Update);
            if (args.size() < std::size_t(update) || args.size() > 1 + std::size_t(update)) continue;
            if (update && !is_same_type(type_of(args.back()), ^^float)) continue;
            if (args.size() > std::size_t(update) &&
                !is_same_type(type_of(args.front()), ^^Context&) &&
                !is_same_type(type_of(args.front()), ^^const Context&)) continue;
            if (args.size() && is_explicit_object_parameter(args.front())) continue;
            if (!is_same_type(return_type_of(member), ^^void) &&
                !is_same_type(return_type_of(member), ^^Status)) continue;
            if (result.methods[i] == info{} || args.size() > parameters_of(result.methods[i]).size())
                result.methods[i] = member;
        }
    }
    return result;
}
#endif

template<class T, class Context, Event E> consteval auto method() {
#if ALPHA_HAS_STATIC_REFLECTION
    constexpr auto member = inspect<T, Context>().methods[static_cast<std::size_t>(E)];
    if constexpr (member != std::meta::info{}) return &[:member:];
#else
    if constexpr (E == Event::Awake && requires { &T::Awake; }) return &T::Awake;
    else if constexpr (E == Event::OnEnable && requires { &T::OnEnable; }) return &T::OnEnable;
    else if constexpr (E == Event::Start && requires { &T::Start; }) return &T::Start;
    else if constexpr (E == Event::Update && requires { &T::Update; }) return &T::Update;
    else if constexpr (E == Event::OnDisable && requires { &T::OnDisable; }) return &T::OnDisable;
    else if constexpr (E == Event::OnDestroy && requires { &T::OnDestroy; }) return &T::OnDestroy;
#endif
    else return nullptr;
}

template<class F, class T, class R, class... Args>
concept Signature = std::is_convertible_v<F, R (T::*)(Args...)> ||
                    std::is_convertible_v<F, R (T::*)(Args...) const> ||
                    std::is_convertible_v<F, R (T::*)(Args...) &> ||
                    std::is_convertible_v<F, R (T::*)(Args...) const &>;

template<class T, class Context, Event E, class... Args>
concept Hook = std::is_member_function_pointer_v<decltype(method<T, Context, E>())> &&
    (Signature<decltype(method<T, Context, E>()), T, void, Args...> ||
     Signature<decltype(method<T, Context, E>()), T, Status, Args...>);

template<class T, class Context, Event E, class... Args>
concept ContextHook = Hook<T, Context, E, Context&, Args...> || Hook<T, Context, E, const Context&, Args...>;

template<class T, class Context, Event E, class... Args>
inline constexpr bool handles = ContextHook<T, Context, E, Args...> || Hook<T, Context, E, Args...>;

template<class T, class Context>
concept HasLifecycle = std::is_class_v<T> && !std::is_abstract_v<T> &&
    (handles<T, Context, Event::Update, float> || handles<T, Context, Event::Start> ||
     handles<T, Context, Event::Awake> || handles<T, Context, Event::OnEnable> ||
     handles<T, Context, Event::OnDisable> || handles<T, Context, Event::OnDestroy>);

template<Event E, class T, class Context, class... Args>
Status call(T& value, Context& ctx, Args... args) {
    return invokeChecked([&] {
        if constexpr (ContextHook<T, Context, E, Args...>) return (value.*method<T, Context, E>())(ctx, args...);
        else return (value.*method<T, Context, E>())(args...);
    });
}

template<bool relaxed = false, class T, class Context>
Status dispatch(Event event, T& t, Context& c, float dt) {
    switch (event) {
    case Event::Awake:
        if constexpr (scripts::handles<T, Context, Event::Awake>)
            return scripts::call<Event::Awake>(t, c);
        else if constexpr (relaxed && requires { t.Awake(c); }) return invokeChecked([&]{ return t.Awake(c); });
        else if constexpr (relaxed && requires { t.Awake(); }) return invokeChecked([&]{ return t.Awake(); });
        break;
    case Event::OnEnable:
        if constexpr (scripts::handles<T, Context, Event::OnEnable>)
            return scripts::call<Event::OnEnable>(t, c);
        else if constexpr (relaxed && requires { t.OnEnable(c); }) return invokeChecked([&]{ return t.OnEnable(c); });
        else if constexpr (relaxed && requires { t.OnEnable(); }) return invokeChecked([&]{ return t.OnEnable(); });
        break;
    case Event::Start:
        if constexpr (scripts::handles<T, Context, Event::Start>)
            return scripts::call<Event::Start>(t, c);
        else if constexpr (relaxed && requires { t.Start(c); }) return invokeChecked([&]{ return t.Start(c); });
        else if constexpr (relaxed && requires { t.Start(); }) return invokeChecked([&]{ return t.Start(); });
        break;
    case Event::Update:
        if constexpr (scripts::handles<T, Context, Event::Update, float>)
            return scripts::call<Event::Update>(t, c, dt);
        else if constexpr (relaxed && requires { t.Update(c, dt); }) return invokeChecked([&]{ return t.Update(c, dt); });
        else if constexpr (relaxed && requires { t.Update(dt); }) return invokeChecked([&]{ return t.Update(dt); });
        break;
    case Event::OnDisable:
        if constexpr (scripts::handles<T, Context, Event::OnDisable>)
            return scripts::call<Event::OnDisable>(t, c);
        else if constexpr (relaxed && requires { t.OnDisable(c); }) return invokeChecked([&]{ return t.OnDisable(c); });
        else if constexpr (relaxed && requires { t.OnDisable(); }) return invokeChecked([&]{ return t.OnDisable(); });
        break;
    case Event::OnDestroy:
        if constexpr (scripts::handles<T, Context, Event::OnDestroy>)
            return scripts::call<Event::OnDestroy>(t, c);
        else if constexpr (relaxed && requires { t.OnDestroy(c); }) return invokeChecked([&]{ return t.OnDestroy(c); });
        else if constexpr (relaxed && requires { t.OnDestroy(); }) return invokeChecked([&]{ return t.OnDestroy(); });
        break;
    }
    return {};
}

template<class Context, class T> decltype(auto) checkpoint(T& value) {
    using U = std::remove_cv_t<T>;
    if constexpr (requires { std::bool_constant<U::saveState>{}; }) {
        if constexpr (U::saveState) return (value);
    }
#if ALPHA_HAS_STATIC_REFLECTION
    else if constexpr (inspect<U, Context>().state != std::meta::info{}) {
        constexpr auto member = inspect<U, Context>().state;
        return (value.[:member:]);
    }
#else
    else if constexpr (requires { &U::state; }) {
        if constexpr (std::is_member_object_pointer_v<decltype(&U::state)>) return (value.state);
    }
#endif
}

}
}
}
