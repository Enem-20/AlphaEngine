#pragma once

#include <Alpha/Contracts/Reflection.hpp>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace Alpha::Engine {
namespace detail {
#if !ALPHA_HAS_STATIC_REFLECTION
template<std::size_t N> struct ComponentName {
    char text[N + 1]{};
};

consteval bool componentPrefix(const char* text, const char* prefix) {
    while (*prefix && *text == *prefix) { ++text; ++prefix; }
    return !*prefix;
}

consteval std::size_t componentStart(const char* signature, const char* marker) {
    std::size_t i = 0;
    while (signature[i] && !componentPrefix(signature + i, marker)) ++i;
    if (!signature[i]) return 0;
    while (*marker++) ++i;
    if (componentPrefix(signature + i, "struct ")) return i + 7;
    if (componentPrefix(signature + i, "class ")) return i + 6;
    return i;
}

template<class T> consteval auto compilerComponentName() {
#if defined(_MSC_VER) && !defined(__clang__)
    constexpr auto signature = __FUNCSIG__;
    constexpr auto first = componentStart(signature, "compilerComponentName<");
    constexpr char end = '>';
#else
    constexpr auto signature = __PRETTY_FUNCTION__;
    constexpr auto first = componentStart(signature, "T = ");
    constexpr char end = ']';
#endif
    constexpr auto last = [=] {
        std::size_t i = 0, pos = 0;
        for (; signature[i]; ++i) if (signature[i] == end) pos = i;
        return pos;
    }();
    static_assert(first && last > first, "Specify a static component type on this compiler");
    ComponentName<last - first> name{};
    for (auto i = first; i < last; ++i) name.text[i - first] = signature[i];
    return name;
}

template<class T> inline constexpr auto inferredComponentName = compilerComponentName<T>();
#endif

template<class T> constexpr const char* componentName() {
    if constexpr (requires { &T::type; }) {
        if constexpr (!std::is_member_pointer_v<decltype(&T::type)> &&
                      std::is_convertible_v<decltype(T::type), const char*>) return T::type;
    }
#if ALPHA_HAS_STATIC_REFLECTION
    return std::define_static_string(std::meta::display_string_of(^^T));
#else
    return inferredComponentName<T>.text;
#endif
}
}

template<class T>
inline constexpr const char* componentType = detail::componentName<std::remove_cvref_t<T>>();

struct Material;

enum class FieldKind { Float, Int, Bool, Vec2, Vec3, Vec4, Texture, Material, Block };
struct FieldBlock {
    std::uint32_t* words;
    std::size_t rows, columns;
    FieldKind scalar;
};
struct FieldValue {
    float numbers[4]{};
    std::int32_t integer{};
    union {
        const char* text{};
        FieldBlock* block;
        const Material* material;
    };
    std::size_t length{};
};
struct ComponentField {
    const char* name;
    FieldKind kind;
    bool (*read)(const void*, FieldValue&) noexcept;
};
struct ComponentView {
    const void* instance{};
    const ComponentField* fields{};
    std::size_t count{};
    const void* schema{};
};
struct ComponentReader {
    const void* context{};
    ComponentView (*find)(const void*, const char*) noexcept = nullptr;
    std::size_t count{};
    const char* (*typeAt)(const void*, std::size_t, const char** alias) noexcept = nullptr;
};
}
