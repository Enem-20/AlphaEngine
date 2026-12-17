#pragma once

#include <Alpha/Engine/Module.hpp>
#include <Alpha/Engine/detail/FieldVisitor.hpp>
#include <algorithm>
#include <array>
#include <string_view>

namespace Alpha::Engine::detail::lua {

template<class T> consteval std::size_t fieldCount() {
    std::size_t count = 0;
    visitFields<T>([&]<auto>(const char*) { ++count; });
    return count;
}

template<class T, class Value> consteval auto fields() {
    struct Field {
        std::string_view name;
        Value T::*member;
    };
    std::array<Field, fieldCount<T>()> result{};
    std::size_t i = 0;
    visitFields<T>([&]<auto member>(const char* name) {
        result[i++] = {name, member};
    });
    return result;
}

inline constexpr auto axes = fields<Vec3, float>();
inline constexpr auto vectors = fields<Transform, Vec3>();

consteval auto setters() {
    constexpr auto length = [] {
        std::size_t result = 0;
        for (auto field : vectors) result = std::max(result, field.name.size());
        return result;
    }();
    std::array<std::array<char, length + 4>, vectors.size()> names{};
    for (std::size_t i = 0; i < vectors.size(); ++i) {
        auto& out = names[i];
        auto name = vectors[i].name;
        std::copy_n("set", 3, out.begin());
        std::copy(name.begin(), name.end(), out.begin() + 3);
        if (out[3] >= 'a' && out[3] <= 'z') out[3] -= 'a' - 'A';
    }
    return names;
}

inline constexpr auto setterNames = setters();

#if !ALPHA_HAS_STATIC_REFLECTION
template<class T> constexpr void assetFields(auto&& visit) {
    visitFields<T>([&]<auto member>(const char* name) {
        using U = std::remove_cvref_t<decltype(std::declval<T>().*member)>;
        using V = std::conditional_t<native::supported<U>(), U, AssetElement<U>>;
        if constexpr (native::supported<V>())
            visit.template operator()<member, V, !native::supported<U>()>(name);
    });
}
#endif

}
