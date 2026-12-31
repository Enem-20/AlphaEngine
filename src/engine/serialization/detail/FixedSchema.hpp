#pragma once

#include <Alpha/Engine/detail/FixedBytes.hpp>
#include <Alpha/Engine/detail/RecordReflection.hpp>
#include <cstdint>
#include <utility>
#include <type_traits>
#if __has_include(<optional>)
#include <optional>
#endif
#if __has_include(<array>)
#include <array>
#endif
#if !ALPHA_MEGADRIVE && __has_include(<vector>) && __has_include(<string>)
#include <string>
#include <vector>
#endif

namespace Alpha::Engine {
namespace fixed_detail {

constexpr unsigned mix(unsigned hash, unsigned value) noexcept {
    return (hash ^ value) * 16777619u;
}

constexpr unsigned hash(const char* text) noexcept {
    unsigned result = 2166136261u;
    while (*text) result = mix(result, static_cast<Byte>(*text++));
    return result;
}

template<class T> consteval unsigned name() {
    if constexpr (requires { &T::type; }) {
        if constexpr (!std::is_member_pointer_v<decltype(&T::type)>)
            if constexpr (requires { typename std::integral_constant<unsigned, hash(T::type)>; })
                return hash(T::type);
    }
#ifdef _MSC_VER
    return hash(__FUNCSIG__);
#else
    const char* type = __PRETTY_FUNCTION__;
    while (*type && !(type[0] == 'T' && type[1] == ' ' && type[2] == '=' && type[3] == ' ')) ++type;
    if (!*type) return hash(__PRETTY_FUNCTION__);
    type += 4;
    unsigned result = 2166136261u;
    while (*type && *type != ';' && *type != ']') result = mix(result, static_cast<Byte>(*type++));
    return result;
#endif
}

struct Unsupported {};

#if ALPHA_HAS_STATIC_REFLECTION
template<class T> consteval bool canVisit() {
    for (auto field : binary::storedMembers<T>()) {
        if (!std::meta::has_identifier(field) || std::meta::is_bit_field(field)) return false;
        auto type = std::meta::type_of(field);
        if (std::meta::is_reference_type(type) || std::meta::is_volatile_type(type) ||
            std::meta::is_const_type(type)) return false;
    }
    return true;
}
#endif

template<class T, class F> constexpr auto fields(T& value, F visit) {
    using U = std::remove_cv_t<T>;
    if constexpr (requires { U::fields(value, visit); }) return U::fields(value, visit);
#if ALPHA_HAS_STATIC_REFLECTION
    else if constexpr (binary::userRecord<U>()) {
        if constexpr (!std::meta::bases_of(^^U, std::meta::access_context::unchecked()).empty())
            return Unsupported{};
        else if constexpr (!canVisit<U>()) return Unsupported{};
        else {
            static constexpr auto members = binary::storedMembers<U>();
            return [&]<std::size_t... I>(std::index_sequence<I...>) {
                return visit(value.[:members[I]:]...);
            }(std::make_index_sequence<members.size()>{});
        }
    }
#endif
    else if constexpr (!std::is_aggregate_v<U> || std::is_union_v<U> || !std::is_standard_layout_v<U>)
        return Unsupported{};
    else if constexpr (std::is_empty_v<U>) return visit();
#if __cpp_structured_bindings >= 202411L
    else {
        auto& [...fields] = value;
        return visit(fields...);
    }
#else
    else if constexpr (!requires { U{{}}; }) return Unsupported{};
#include <Alpha/Engine/detail/FixedFields.inc>
    else return Unsupported{};
#endif
}

template<class T> struct Sequence {
    static constexpr unsigned tag = 0;
};
template<class T> inline constexpr bool optional = false;
#if __has_include(<optional>)
template<class T> inline constexpr bool optional<std::optional<T>> = true;
#endif
template<class T> inline constexpr std::size_t arrayExtent = ~std::size_t{};
#if __has_include(<array>)
template<class T, std::size_t N> inline constexpr std::size_t arrayExtent<std::array<T, N>> = N;
#endif
#if !ALPHA_MEGADRIVE && __has_include(<vector>) && __has_include(<string>)
template<class T, class A> struct Sequence<std::vector<T, A>> {
    static constexpr unsigned tag = 'v';
};
template<class C, class Traits, class A> struct Sequence<std::basic_string<C, Traits, A>> {
    static constexpr unsigned tag = 's';
};
#endif

template<class T> consteval unsigned schema();

template<class... F> struct Members {
    static consteval unsigned digest() {
        unsigned result = 2166136261u;
        ((result = mix(result, schema<std::remove_cv_t<F>>())), ...);
        return result;
    }
};

struct Describe {
    template<class... F> constexpr Members<F...> operator()(F&...) const { return {}; }
};

template<class T> using Layout = decltype(fields(std::declval<T&>(), Describe{}));

// Only plain aggregates whose stored fields cover every byte can be copied
// as a block. Custom visitors, bools and variable-size fields still require
// per-field encoding and validation.
template<class T> consteval bool wordRecord() {
#if ALPHA_HAS_STATIC_REFLECTION
    if constexpr (std::is_const_v<T> || std::is_volatile_v<T>) return false;
    else if constexpr (std::is_integral_v<T> || std::is_same_v<T, float>) return sizeof(T) == 4;
    else if constexpr (!binary::userRecord<T>() || !std::is_aggregate_v<T> || !std::is_standard_layout_v<T> ||
                       !std::is_trivially_copyable_v<T> || requires(T& v) { T::fields(v, Describe{}); } ||
                       requires(const T& v) { T::fields(v, Describe{}); })
        return false;
    else if constexpr (std::is_same_v<Layout<T>, Unsupported>) return false;
    else return []<class... F>(Members<F...>) {
        return (0u + ... + sizeof(F)) == sizeof(T) && (wordRecord<F>() && ...);
    }(Layout<T>{});
#else
    // A user-defined tuple protocol can reorder members in structured bindings.
    return false;
#endif
}

template<class T> consteval unsigned schema() {
    if constexpr (std::is_same_v<T, bool>) return 'b';
    else if constexpr (std::is_same_v<T, char>) return 'c';
    else if constexpr (std::is_integral_v<T>) return mix(std::is_signed_v<T> ? 'i' : 'u', sizeof(T));
    else if constexpr (std::is_floating_point_v<T>) return mix('f', sizeof(T));
    else if constexpr (std::is_enum_v<T>) return mix(name<T>(), schema<std::underlying_type_t<T>>());
    else if constexpr (optional<T>) return mix('?', schema<typename T::value_type>());
    else if constexpr (arrayExtent<T> != ~std::size_t{})
        return mix(mix('[', arrayExtent<T>), schema<typename T::value_type>());
    else if constexpr (Sequence<T>::tag) return mix(Sequence<T>::tag, schema<typename T::value_type>());
    else if constexpr (std::is_bounded_array_v<T>)
        return mix(mix('[', std::extent_v<T>), schema<std::remove_extent_t<T>>());
    else if constexpr (std::is_same_v<Layout<T>, Unsupported>) return 0;
    else return mix(name<T>(), Layout<T>::digest());
}

}

template<class T> consteval unsigned fixedSchema() {
    return fixed_detail::schema<std::remove_cvref_t<T>>();
}

}
