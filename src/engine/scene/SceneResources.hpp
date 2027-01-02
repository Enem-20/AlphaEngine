#pragma once

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/ComponentSystems.hpp>

#if ALPHA_HAS_STATIC_REFLECTION
#include <meta>
#endif

namespace Alpha::Engine::Game::scene_detail {
template<class System>
struct Hooks {
    static constexpr bool prepares = requires { &System::prepare; };
    static constexpr bool starts = ComponentStart<System> || requires { &System::start; };
    static constexpr bool updates = ComponentUpdate<System> || requires { &System::update; };
    static constexpr bool draws = requires { &System::draw; };
    static consteval bool unambiguous() {
        if constexpr (requires { &System::startEach; })
            if (!ComponentStart<System> || requires { &System::start; }) return false;
        if constexpr (requires { &System::updateEach; })
            if (!ComponentUpdate<System> || requires { &System::update; }) return false;
#if ALPHA_HAS_STATIC_REFLECTION
        using namespace std::meta;
        for (auto member : members_of(^^System, access_context::unprivileged())) {
            if (!has_identifier(member)) continue;
            const auto name = identifier_of(member);
            if ((!prepares && name == "prepare") || (!starts && name == "start") || (!updates && name == "update") ||
                (!draws && name == "draw") || (!ComponentStart<System> && name == "startEach") ||
                (!ComponentUpdate<System> && name == "updateEach")) return false;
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

    template<class T>
    static constexpr bool reads = std::is_const_v<std::remove_reference_t<T>>;
    template<class T>
    static constexpr bool permits = ((!std::same_as<std::remove_cvref_t<T>, std::remove_cvref_t<Types>> ||
                                         (reads<T> && reads<Types>)) && ...);
    template<class... Other>
    static consteval bool compatible(Access<Other...>) {
        return (permits<Other> && ...);
    }
};

// Only a static resource-only update can run outside the scene's owner thread.
template<class... Refs>
Access<Refs...> resourceSignature(Status (*)(float, Refs...));

template<class S> concept ResourceUpdate = requires { resourceSignature(&S::update); };
template<class S> using UpdateAccess = decltype(resourceSignature(&S::update));

#if !ALPHA_PS1
template<class S, class T>
consteval bool independent() {
    if constexpr (ResourceUpdate<S> && ResourceUpdate<T>)
        return phaseOf<S>() == phaseOf<T>() && priority<S>() == priority<T>() &&
               !waitsFor<T, S>() && UpdateAccess<S>::compatible(UpdateAccess<T>{});
    else return false;
}

// Group adjacent updates only. No system can move across a scene mutation,
// missing hook, explicit dependency, resource conflict or priority boundary.
template<class Tuple, std::size_t First, std::size_t End = First + 1>
consteval std::size_t batchSize() {
    if constexpr (End < std::tuple_size_v<Tuple>) {
        constexpr bool fits = []<std::size_t... I>(std::index_sequence<I...>) {
            return (independent<std::tuple_element_t<First + I, Tuple>, std::tuple_element_t<End, Tuple>>() && ...);
        }(std::make_index_sequence<End - First>{});
        if constexpr (fits) return batchSize<Tuple, First, End + 1>();
    }
    return End - First;
}
#endif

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
    if constexpr (H::starts && !ComponentStart<System>)
        if (!Lifecycle<Scenes>::template accepts<All...>(&System::start)) return false;
    if constexpr (H::updates && !ComponentUpdate<System>) {
        if constexpr (ResourceUpdate<System>) {
            if (!UpdateAccess<System>::template valid<All...>) return false;
        } else if (!Update<Scenes, Commands>::template accepts<All...>(&System::update) &&
                   !TimedUpdate<Scenes>::template accepts<All...>(&System::update)) return false;
    }
    if constexpr (H::draws)
        if (!Lifecycle<Scenes>::template accepts<All...>(&System::draw)) return false;
    return H::starts || H::updates || H::draws;
}
}
