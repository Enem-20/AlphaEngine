#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/detail/RecordReflection.hpp>
#include <Alpha/Engine/detail/ContainerSchema.hpp>
#include <array>
#include <concepts>
#include <functional>
#include <memory>
#include <optional>
#include <tuple>
#include <type_traits>
#include <vector>

namespace Alpha::Engine {
namespace binary {
#if ALPHA_HAS_STATIC_REFLECTION
template<class T> consteval auto reflectedMembers() {
    static constexpr auto fields = storedMembers<T>();
    template for (constexpr auto m : fields) {
        using Field = FieldType<m>;
        static_assert(!std::meta::is_bit_field(m) && std::meta::has_identifier(m) &&
                      !std::is_rvalue_reference_v<Field> && !std::is_member_pointer_v<Field> && !std::is_volatile_v<Field>,
                      "Use a stable ID, AssetRef<T> or [[=Alpha::Engine::transient]] for runtime-only fields");
    }
    return fields;
}

template<class T> consteval bool needsConstructor() {
    if constexpr (Container<T> || !reflected<T>) return false;
    else {
        static constexpr auto fields = reflectedMembers<T>();
        if constexpr (!std::default_initializable<T>) return true;
        template for (constexpr auto m : fields) {
            using Field = FieldType<m>;
            if constexpr (std::is_lvalue_reference_v<Field> || std::is_const_v<Field> ||
                          (!std::is_array_v<Field> && !std::is_move_assignable_v<Field>)) return true;
        }
        return []<std::size_t... I>(std::index_sequence<I...>) {
            return requires {
                { T::restore(std::declval<std::remove_cv_t<FieldType<fields[I]>>>()...) } -> std::same_as<Result<T>>;
            };
        }(std::make_index_sequence<fields.size()>{});
    }
}

template<class T> inline constexpr bool constructRecord = needsConstructor<T>();

template<class T> consteval bool needsElements() {
    if constexpr (Container<T> || !requires { std::tuple_size<T>::value; } || reflected<T>) return false;
    else if constexpr (std::default_initializable<T> && std::is_move_assignable_v<T>) return false;
    else return []<std::size_t... I>(std::index_sequence<I...>) {
        return !(std::is_reference_v<std::tuple_element_t<I, T>> || ...);
    }(std::make_index_sequence<std::tuple_size_v<T>>{});
}
template<class T> inline constexpr bool constructElements = needsElements<T>();

template<class T, std::size_t I> consteval auto elementType() {
    if constexpr (constructElements<T>) return std::meta::remove_cv(^^std::tuple_element_t<I, T>);
    else return std::meta::remove_cv(std::meta::type_of(reflectedMembers<T>()[I]));
}
template<class T, std::size_t I> using Declared = [:elementType<T, I>():];
template<class T, std::size_t I> using Element = std::conditional_t<
    std::is_lvalue_reference_v<Declared<T, I>>,
    std::reference_wrapper<std::remove_reference_t<Declared<T, I>>>, Declared<T, I>>;

template<class T, std::size_t I> decltype(auto) argument(Element<T, I>& item) {
    if constexpr (std::is_lvalue_reference_v<Declared<T, I>>) return item.get();
    else return std::move(item);
}
template<class T> consteval auto arity() {
    if constexpr (constructElements<T>) return std::tuple_size_v<T>;
    else return reflectedMembers<T>().size();
}

template<class T, class Read>
Result<T> construct(Read&& read) {
    return [&]<std::size_t... I>(std::index_sequence<I...>) -> Result<T> {
        std::tuple<std::optional<Element<T, I>>...> values;
        std::vector<std::function<Status()>> after;
        auto one = [&]<std::size_t N>() -> Status {
            return read.template operator()<Element<T, N>, N>(std::get<N>(values), after);
        };
        Status status;
        if (!((status = one.template operator()<I>()) && ...))
            return std::unexpected(std::move(status).error());
        for (auto& bind : after)
            if (auto result = bind(); !result) return std::unexpected(std::move(result).error());
        if constexpr (requires {
            { T::restore(argument<T, I>(*std::get<I>(values))...) } -> std::same_as<Result<T>>;
        }) {
            return T::restore(argument<T, I>(*std::get<I>(values))...);
        } else {
            static_assert(requires { T{argument<T, I>(*std::get<I>(values))...}; },
                          "Provide a constructor or static Result<T> restore(...) in saved field order");
            return T{argument<T, I>(*std::get<I>(values))...};
        }
    }(std::make_index_sequence<arity<T>()>{});
}
#endif
}
}
