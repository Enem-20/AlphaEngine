#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/SystemOrder.hpp>

#if ALPHA_HAS_STATIC_REFLECTION
#include <meta>
#endif

namespace Alpha::Engine::Game::scene_detail {
template<class System>
struct Hooks {
    static constexpr bool prepares = requires { &System::prepare; };
    static constexpr bool starts = requires { &System::start; };
    static constexpr bool updates = requires { &System::update; };
    static constexpr bool draws = requires { &System::draw; };
    static consteval bool unambiguous() {
#if ALPHA_HAS_STATIC_REFLECTION
        using namespace std::meta;
        for (auto member : members_of(^^System, access_context::unprivileged())) {
            if (!has_identifier(member)) continue;
            const auto name = identifier_of(member);
            if ((!prepares && name == "prepare") || (!starts && name == "start") || (!updates && name == "update") ||
                (!draws && name == "draw")) return false;
        }
#endif
        return true;
    }
};

template<class System> struct NoResource {};

template<class System>
consteval auto resourceType() {
    if constexpr (requires { typename System::Resource; })
        return std::type_identity<typename System::Resource>{};
    else return std::type_identity<NoResource<System>>{};
}

template<class System>
using Resource = typename decltype(resourceType<System>())::type;

template<class... Types>
struct Access {
    template<class... Systems>
    static constexpr bool valid = ((std::is_lvalue_reference_v<Types> &&
                                    once<std::remove_cvref_t<Types>, Resource<Systems>...>) && ...);

    template<class... Resources>
    static Status call(std::tuple<Resources...>& data, auto&& invoke) {
        return invoke(static_cast<Types>(std::get<std::remove_cvref_t<Types>>(data))...);
    }
};

template<class... Args>
struct Signature {
    template<class Owner, class... Refs>
    static Access<Refs...> match(Status (Owner::*)(Args..., Refs...));
    template<class Owner, class... Refs>
    static Access<Refs...> match(Status (Owner::*)(Args..., Refs...) const);

    template<class... Systems>
    static consteval bool accepts(auto method) {
        if constexpr (requires { match(method); })
            return decltype(match(method))::template valid<Systems...>;
        else return false;
    }
};

template<class Scenes>
using Lifecycle = Signature<Runtime&, Scenes&>;
template<class Scenes, class Commands>
using Update = Signature<Runtime&, Scenes&, float, const Commands&>;

// A system which only needs elapsed time has no dependency on the game's input type.
template<class Scenes>
using TimedUpdate = Signature<Runtime&, Scenes&, float>;

template<class System, class Scenes, class Commands, class... All>
consteval bool valid() {
    if constexpr (sizeof...(All) == 0) return valid<System, Scenes, Commands, System>();
    using State = Resource<System>;
    if constexpr (!std::default_initializable<State> || !once<State, Resource<All>...> ||
                  !std::same_as<State, std::remove_cvref_t<State>> ||
                  (std::same_as<State, All> || ...)) return false;
    using H = Hooks<System>;
    if constexpr (!H::unambiguous()) return false;
    if constexpr (H::prepares) {
        if constexpr (!requires { typename Scenes::Pending; typename Scenes::BodyBudget; }) return false;
        else if constexpr (!std::is_convertible_v<decltype(&System::prepare),
            Status (*)(const typename Scenes::Pending&, typename Scenes::BodyBudget&)>) return false;
    }
    if constexpr (H::starts)
        if (!Lifecycle<Scenes>::template accepts<All...>(&System::start)) return false;
    if constexpr (H::updates)
        if (!Update<Scenes, Commands>::template accepts<All...>(&System::update) &&
            !TimedUpdate<Scenes>::template accepts<All...>(&System::update)) return false;
    if constexpr (H::draws)
        if (!Lifecycle<Scenes>::template accepts<All...>(&System::draw)) return false;
    return H::starts || H::updates || H::draws;
}
}
