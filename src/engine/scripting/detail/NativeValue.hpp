#pragma once

#include <Alpha/Engine/Bindings.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/Reflection.hpp>

#include <concepts>
#include <limits>
#include <string_view>

#include <cmath>
#include <memory>
#include <new>

namespace Alpha::Engine::detail::native {

template<class T> inline constexpr bool assetPath = false;

inline NativeValue error(std::string_view message) noexcept {
    return {.kind = NativeKind::Error, .text = message.data(), .length = message.size()};
}

template<class T> consteval bool supported() {
    using U = std::remove_cvref_t<T>;
    if constexpr (std::is_volatile_v<std::remove_reference_t<T>>) return false;
#if ALPHA_HAS_STATIC_REFLECTION
    else if constexpr (std::is_enum_v<U>) return std::meta::is_enumerable_type(^^U);
#endif
    else if constexpr (std::is_integral_v<U>) return sizeof(U) <= sizeof(std::int64_t);
    else return assetPath<U> || std::same_as<U, float> || std::same_as<U, double> ||
                std::same_as<U, std::string> || std::same_as<U, std::string_view>;
}

template<class T> NativeValue value(T&& input) noexcept {
    using U = std::remove_cvref_t<T>;
    static_assert(supported<T>());
    if constexpr (assetPath<U>) {
        return native::value(input.path);
    } else if constexpr (std::is_enum_v<U>) {
        return native::value(std::to_underlying(input));
    } else if constexpr (std::same_as<U, bool>) {
        return {.kind = NativeKind::Boolean, .boolean = input};
    } else if constexpr (std::is_integral_v<U>) {
        if constexpr (std::is_unsigned_v<U>) {
            if (input > static_cast<std::uint64_t>(INT64_MAX))
                return error("Integer result out of range");
        }
        return {.kind = NativeKind::Integer, .integer = static_cast<std::int64_t>(input)};
    } else if constexpr (std::is_floating_point_v<U>) {
        if (!std::isfinite(input)) return error("Non-finite result");
        return {.kind = NativeKind::Number, .number = input};
    } else {
        auto* text = new (std::nothrow) std::string(std::forward<T>(input));
        if (!text) return error("Cannot allocate string result");
        return {.kind = NativeKind::String, .text = text->data(), .length = text->size(),
                .object = text, .release = [](void* p) noexcept { delete static_cast<std::string*>(p); }};
    }
}

template<class T> std::remove_cvref_t<T> argument(const NativeValue& input) noexcept {
    using U = std::remove_cvref_t<T>;
    if constexpr (assetPath<U>) return {argument<std::string>(input)};
    else if constexpr (std::same_as<U, bool>) return input.boolean;
    else if constexpr (std::is_enum_v<U>) return static_cast<U>(argument<std::underlying_type_t<U>>(input));
    else if constexpr (std::is_arithmetic_v<U>) {
        return input.kind == NativeKind::Integer ? static_cast<U>(input.integer) : static_cast<U>(input.number);
    } else {
        return U(input.text ? input.text : "", input.length);
    }
}

template<class T> int cost(const NativeValue& input) noexcept {
    using U = std::remove_cvref_t<T>;
    if constexpr (std::same_as<U, bool>) {
        return input.kind == NativeKind::Boolean ? 0 : -1;
    } else if constexpr (std::is_enum_v<U>) {
        using I = std::underlying_type_t<U>;
        const auto rank = cost<I>(input);
        if (rank < 0) return -1;
        const auto raw = argument<I>(input);
#if ALPHA_HAS_STATIC_REFLECTION
        static constexpr auto entries = std::define_static_array(std::meta::enumerators_of(^^U));
        template for (constexpr auto entry : entries) {
            if (std::to_underlying([:entry:]) == raw) return rank + 1;
        }
#endif
        return -1;
    } else if constexpr (std::is_integral_v<U>) {
        if (input.kind != NativeKind::Integer) return -1;
        if constexpr (std::is_unsigned_v<U>) {
            if (input.integer < 0 || static_cast<std::uint64_t>(input.integer) > std::numeric_limits<U>::max())
                return -1;
        } else if (input.integer < std::numeric_limits<U>::lowest() ||
                   input.integer > std::numeric_limits<U>::max()) return -1;
        return 0;
    } else if constexpr (std::is_floating_point_v<U>) {
        if (input.kind != NativeKind::Integer && input.kind != NativeKind::Number) return -1;
        const auto d = argument<double>(input);
        if (!std::isfinite(d) || std::abs(d) > std::numeric_limits<U>::max() ||
            (d != 0 && static_cast<U>(d) == 0)) return -1;
        return (input.kind == NativeKind::Integer ? 2 : 0) + int(std::same_as<U, float>);
    } else {
        return input.kind == NativeKind::String && (input.text || !input.length) ? 0 : -1;
    }
}

template<class T> struct ResultTraits {
    using type = T;
    static constexpr bool checked = false;
};
template<class T> struct ResultTraits<std::expected<T, std::string>> {
    using type = T;
    static constexpr bool checked = true;
};
template<class T> using Unwrap = typename ResultTraits<std::remove_cvref_t<T>>::type;
template<class T> inline constexpr bool isResult = ResultTraits<std::remove_cvref_t<T>>::checked;

template<class R> consteval bool returnedObject() {
    using T = Unwrap<R>;
    if constexpr (std::is_reference_v<R> || !std::is_class_v<T> || supported<T>()) return false;
#if ALPHA_HAS_STATIC_REFLECTION
    else if constexpr (!std::meta::is_complete_type(^^T)) return false;
    else {
        using namespace std::meta;
        for (auto scope = parent_of(dealias(^^T)); scope != ^^::; scope = parent_of(scope))
            if (scope == ^^std) return false;
        using Source = std::conditional_t<isResult<R>, T, R>;
        return std::is_constructible_v<std::remove_cv_t<T>, Source&&> && std::is_destructible_v<T>;
    }
#else
    else return true;
#endif
}

template<class T> const NativeType& returnedType() noexcept;

template<class T>
struct Returned {
    NativeObject handle;
    alignas(T) std::byte storage[sizeof(T)];

    template<class U>
    explicit Returned(U&& source) {
        handle = {&returnedType<T>(), ::new (storage) T(std::forward<U>(source))};
    }
    Returned(const Returned&) = delete;
    Returned& operator=(const Returned&) = delete;
    ~Returned() { std::destroy_at(static_cast<T*>(handle.instance)); }
};

template<class R> NativeValue resultValue(R&& result) noexcept {
    using T = std::remove_cvref_t<R>;
    if constexpr (isResult<T>) {
        if (!result) {
            auto failure = value(std::forward<R>(result).error());
            if (failure.kind == NativeKind::String) failure.kind = NativeKind::Failure;
            return failure;
        }
        if constexpr (std::is_void_v<Unwrap<T>>) return value(true);
        else return resultValue(*std::forward<R>(result));
    } else if constexpr (supported<T>()) {
        return value(std::forward<R>(result));
    } else {
        static_assert(std::is_standard_layout_v<Returned<T>>);
        auto* owner = new (std::nothrow) Returned<T>(std::forward<R>(result));
        if (!owner) return error("Cannot allocate native result");
        return {.kind = NativeKind::Returned, .object = &owner->handle,
                .release = [](void* ptr) noexcept { delete static_cast<Returned<T>*>(ptr); }};
    }
}

template<class... Args>
int scoreArguments(const NativeValue* args) noexcept {
    int rank = 0;
    if constexpr (sizeof...(Args)) {
        if (!args) return -1;
        std::size_t i = 0;
        for (int part : {cost<Args>(args[i++])...}) {
            if (part < 0) return -1;
            rank += part;
        }
    }
    return rank;
}

}
