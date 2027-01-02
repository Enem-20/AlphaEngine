#pragma once

#include "SceneComponents.hpp"
#include <Alpha/Engine/ComponentRef.hpp>
#include <Alpha/Contracts/Reflection.hpp>
#if ALPHA_HAS_STATIC_REFLECTION
#include <Alpha/Engine/detail/FieldVisitor.hpp>
#endif

namespace Gameplay::Layout {

template<class T> inline constexpr bool assetField = false;
template<Alpha::Engine::AssetType T> inline constexpr bool assetField<Alpha::Engine::AssetRef<T>> = true;
template<class T> inline constexpr bool wideInteger = std::is_integral_v<T> && sizeof(T) >= 8;
template<class T> inline constexpr bool characterArray =
    std::is_array_v<T> && std::is_same_v<std::remove_extent_t<T>, char>;
template<class T> inline constexpr bool fixedText = requires(T& value, const char* text) {
    T::fixed_capacity;
    value.c_str();
    value = T(text);
};
template<class T> inline constexpr bool textProperty = characterArray<T> || fixedText<T> ||
    assetField<T> || wideInteger<T>
#if !ALPHA_PS1
    || std::is_same_v<T, std::string>
#endif
    ;

template<class T> bool parseInteger(T& field, const char* text) {
    using U = std::make_unsigned_t<T>;
    const bool negative = *text == '-';
    if (negative) {
        if constexpr (std::is_unsigned_v<T>) return false;
        ++text;
    }
    if (!*text) return false;
    const U limit = U((std::numeric_limits<T>::max)()) + U(negative);
    U value{};
    for (; *text; ++text) {
        const unsigned digit = unsigned(*text - '0');
        if (digit > 9 || value > (limit - digit) / 10) return false;
        value = value * 10 + digit;
    }
    field = static_cast<T>(negative ? U(0) - value : value);
    return true;
}

template<class T> bool assignText(T& field, const char* text) {
    if constexpr (assetField<T>) {
        if (*text == '/' || std::strpbrk(text, "\\:") || std::strstr(text, "../") ||
            !std::strcmp(text, "..") || std::strstr(text, "/..")) return false;
        return assignText(field.path, text);
    } else if constexpr (wideInteger<T>) {
        return parseInteger(field, text);
    } else if constexpr (characterArray<T>) {
        const auto size = std::strlen(text);
        if (size >= sizeof(field)) return false;
        std::memset(field, 0, sizeof(field));
        std::memcpy(field, text, size);
        return true;
    } else if constexpr (fixedText<T>) {
        if (std::strlen(text) > T::fixed_capacity) return false;
        field = T(text);
        return true;
    } else {
        field = text;
        return true;
    }
}

template<class T> bool setProperty(T& field, const Property& input) {
    if (const char* text = input.literal()) {
        if constexpr (textProperty<T>) return assignText(field, text);
        else return false;
    }
    if constexpr (Alpha::Engine::SceneReference<T>) {
        return input.value >= 0 && input.value <= 2147483647. && assign(field.id, input.value);
    } else if constexpr (wideInteger<T>) {
        return input.value >= -9007199254740991. && input.value <= 9007199254740991. && assign(field, input.value);
    } else if constexpr (std::is_arithmetic_v<T>) return assign(field, input.value);
#if ALPHA_HAS_STATIC_REFLECTION
    else if constexpr (std::is_enum_v<T>) {
        std::underlying_type_t<T> raw{};
        if (!assign(raw, input.value)) return false;
        bool valid{};
        Alpha::Engine::detail::visitEnumerators<T>([&]<T item>(auto) {
            if (static_cast<decltype(raw)>(item) == raw) {
                field = item;
                valid = true;
            }
        });
        return valid;
    }
#endif
    else return false;
}

#if ALPHA_EDITOR
template<class T> std::string propertyText(const T& value) {
    if constexpr (wideInteger<T>) return std::to_string(value);
    else if constexpr (assetField<T>) return value.path;
    else if constexpr (characterArray<T>) {
        const auto* end = static_cast<const char*>(std::memchr(value, 0, sizeof(value)));
        return {value, end ? std::size_t(end - value) : sizeof(value)};
    } else return value.c_str();
}
#endif
}
