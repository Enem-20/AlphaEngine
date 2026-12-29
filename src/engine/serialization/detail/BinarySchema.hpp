#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/detail/Records.hpp>
#include <Alpha/Engine/detail/Graph.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Alpha::Engine::binary {

template<class, template<class...> class>
inline constexpr bool instanceOf = false;
template<template<class...> class C, class... T>
inline constexpr bool instanceOf<C<T...>, C> = true;

template<class T> inline constexpr bool array = std::is_bounded_array_v<T>;
template<class T, std::size_t N> inline constexpr bool array<std::array<T, N>> = true;

template<class T> inline constexpr bool unsupported = false;
template<class T> struct Embedded;
template<class T> inline constexpr bool tuple = instanceOf<T, std::tuple> || instanceOf<T, std::pair>;

template<class T> auto fields(T& value) {
    using U = std::remove_cv_t<T>;
    if constexpr (requires { U::fields(value); }) return U::fields(value);
    else if constexpr (requires { value.fields(); }) return value.fields();
#if ALPHA_HAS_STATIC_REFLECTION
    else static_assert(unsupported<U>, "Expected an aggregate or fields() returning std::tie");
#else
    else if constexpr (!std::is_aggregate_v<U> || std::is_union_v<U>)
        static_assert(unsupported<U>, "Expected a serializable value or fields() returning std::tie");
    else if constexpr (std::is_empty_v<U>) return std::tie();
    else if constexpr (!requires { U{{}}; }) static_assert(unsupported<U>, "Supply fields() returning std::tie for this type");
#include <Alpha/Engine/detail/AggregateFields.inc>
    else static_assert(unsupported<U>, "Increase ALPHA_COMPAT_FIELDS, use C++26 reflection or supply fields()");
#endif
}

enum class Shape { value, owned, borrowed, opaque };
template<class T, class... Seen> consteval Shape shape() {
    using U = std::remove_cvref_t<T>;
    if constexpr ((std::same_as<U, Seen> || ...)) return Shape::value;
    else if constexpr (graph::link<U> != graph::Link::none) {
        using P = graph::Pointee<U>;
        if constexpr (!std::is_object_v<P> || std::is_volatile_v<P> || !requires { sizeof(P); })
            return Shape::opaque;
        else if constexpr (graph::link<U> == graph::Link::raw || graph::link<U> == graph::Link::reference)
            return Shape::borrowed;
        else return std::max(Shape::owned, shape<P, U, Seen...>());
    }
    else if constexpr (std::is_arithmetic_v<U> || std::is_enum_v<U> || std::same_as<U, std::string> ||
                       std::is_null_pointer_v<U> || requires { Embedded<U>::tag; }) return Shape::value;
    else if constexpr (array<U>) return shape<decltype(std::declval<U&>()[0]), U, Seen...>();
    else if constexpr (Container<U> || instanceOf<U, std::optional>)
        return shape<typename U::value_type, U, Seen...>();
#if ALPHA_HAS_STATIC_REFLECTION
    else if constexpr (reflected<U> && !std::meta::bases_of(^^U, std::meta::access_context::unchecked()).empty())
        return Shape::opaque;
    else if constexpr (reflected<U>) {
        Shape result{};
        static constexpr auto list = storedMembers<U>();
        template for (constexpr auto member : list) {
            using F = FieldType<member>;
            if constexpr (std::is_reference_v<F>) result = std::max(result, Shape::borrowed);
            else result = std::max(result, shape<F, U, Seen...>());
        }
        return result;
    }
#endif
    else {
        auto members = []<class Tuple>(std::type_identity<Tuple>) {
            return []<std::size_t... I>(std::index_sequence<I...>) {
                return std::max({Shape::value, shape<std::tuple_element_t<I, Tuple>, U, Seen...>()...});
            }(std::make_index_sequence<std::tuple_size_v<Tuple>>{});
        };
        if constexpr (tuple<U>) return members(std::type_identity<U>{});
        else if constexpr ((ALPHA_HAS_STATIC_REFLECTION || !std::is_aggregate_v<U>) &&
                           !requires(U& value) { U::fields(value); } && !requires(U& value) { value.fields(); })
            return Shape::opaque;
        else return members(std::type_identity<decltype(fields(std::declval<U&>()))>{});
    }
}

template<class T, class... Parents>
constexpr void describe(std::string& out) {
    using U = std::remove_cvref_t<T>;
    if constexpr ((std::is_same_v<U, Parents> || ...)) {
        constexpr bool matches[] = {std::is_same_v<U, Parents>...};
        out += '@';
        out += std::to_string(std::find(std::begin(matches), std::end(matches), true) - std::begin(matches));
        out += ':';
    } else if constexpr (graph::link<U> != graph::Link::none) {
        graph::checkLink<U>();
        out += '&';
        out += static_cast<char>(graph::link<U>);
        describe<graph::Pointee<U>, U, Parents...>(out);
    } else if constexpr (std::is_same_v<U, bool>) {
        out += 'b';
    } else if constexpr (std::is_same_v<U, char>) {
        out += 'c';
    } else if constexpr (std::is_enum_v<U>) {
        out += 'e';
        describe<std::underlying_type_t<U>>(out);
    } else if constexpr (std::is_arithmetic_v<U>) {
        if constexpr (std::is_integral_v<U>) {
            static_assert(std::numeric_limits<U>::digits + std::is_signed_v<U> == sizeof(U) * 8);
            out += std::is_signed_v<U> ? 'i' : 'u';
        } else {
            static_assert(std::numeric_limits<U>::is_iec559 && (sizeof(U) == 4 || sizeof(U) == 8),
                          "Use IEEE-754 float or double");
            out += 'f';
        }
        out += static_cast<char>(sizeof(U));
    } else if constexpr (std::is_same_v<U, std::string>) {
        out += 's';
    } else if constexpr (requires { Embedded<U>::tag; }) {
        out += Embedded<U>::tag;
    } else if constexpr (array<U>) {
        out += 'a';
        if constexpr (std::is_bounded_array_v<U>) out += std::to_string(std::extent_v<U>);
        else out += std::to_string(std::tuple_size_v<U>);
        out += ':';
        describe<decltype(std::declval<U&>()[0]), U, Parents...>(out);
    } else if constexpr (instanceOf<U, std::optional>) {
        out += '?';
        describe<typename U::value_type, U, Parents...>(out);
    } else if constexpr (Container<U>) {
        out += containerSchema<U>.tag;
        if constexpr (mapping<U>) {
            describe<typename U::key_type, U, Parents...>(out);
            describe<typename U::mapped_type, U, Parents...>(out);
        } else describe<typename U::value_type, U, Parents...>(out);
    } else {
        out += tuple<U> ? '(' : '{';
        if constexpr (requires { &U::type; }) {
            if constexpr (!std::is_member_pointer_v<decltype(&U::type)> &&
                          std::is_convertible_v<decltype(U::type), std::string_view>) {
                const std::string_view id = U::type;
                out += std::to_string(id.size());
                out += ':';
                out += id;
            }
        }
        auto members = [&]<class Tuple>(std::type_identity<Tuple>) {
            [&]<std::size_t... I>(std::index_sequence<I...>) {
                static_assert(tuple<U> || (std::is_lvalue_reference_v<std::tuple_element_t<I, Tuple>> && ...),
                              "fields() must return a tuple of references");
                (describe<std::tuple_element_t<I, Tuple>, U, Parents...>(out), ...);
            }(std::make_index_sequence<std::tuple_size_v<Tuple>>{});
        };
#if ALPHA_HAS_STATIC_REFLECTION
        if constexpr (reflected<U>) {
            static constexpr auto list = reflectedMembers<U>();
            template for (constexpr auto member : list) {
                using Field = [:std::meta::type_of(member):];
                if constexpr (std::is_lvalue_reference_v<Field>)
                    describe<std::reference_wrapper<std::remove_reference_t<Field>>, U, Parents...>(out);
                else describe<Field, U, Parents...>(out);
            }
        } else
#endif
        if constexpr (tuple<U>) members(std::type_identity<U>{});
        else members(std::type_identity<decltype(fields(std::declval<U&>()))>{});
        out += tuple<U> ? ')' : '}';
    }
}

template<class T> constexpr std::string header() {
    std::string result = "AES\1";
    describe<T>(result);
    return result;
}

// Reuse the schema bytes for every instance. Types with runtime identifiers
// must still construct their header on demand.
template<class T> auto archiveHeader() {
    if constexpr (requires { typename std::integral_constant<std::size_t, header<T>().size()>; }) {
        static constexpr auto bytes = [] {
            std::array<char, header<T>().size()> result{};
            const auto schema = header<T>();
            std::copy(schema.begin(), schema.end(), result.begin());
            return result;
        }();
        return std::string_view(bytes.data(), bytes.size());
    } else return header<T>();
}
}
