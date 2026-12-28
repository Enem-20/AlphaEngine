#pragma once

#include <type_traits>
#include <Alpha/Contracts/Reflection.hpp>
#if ALPHA_HAS_STATIC_REFLECTION
#include <meta>
#endif

namespace Alpha::Engine::Behavior {
// Extract the actual signature from the selected symbol at compile time.
// No dispatch table, strings or type metadata are kept in the game.
template <class Signature> struct Function;
template <class R, class... A> struct Function<R(A...)> {
    static_assert(sizeof...(A) <= 3);
    template <auto Symbol> static consteval bool matches() {
#if ALPHA_HAS_STATIC_REFLECTION
        using namespace std::meta;
        constexpr auto target = reflect_function(*Symbol);
        auto params = parameters_of(target);
        unsigned i = 0;
        return is_same_type(return_type_of(target), ^^R) && params.size() == sizeof...(A) &&
               (is_same_type(type_of(params[i++]), ^^A) && ...);
#else
        return std::is_convertible_v<decltype(Symbol), R (*)(A...)>;
#endif
    }
    template <auto Symbol> static constexpr R invoke(A... args) {
        static_assert(matches<Symbol>(), "ECS graph function changed signature. Reopen and save the graph.");
        return Symbol(args...);
    }
};
} // namespace Alpha::Engine::Behavior
