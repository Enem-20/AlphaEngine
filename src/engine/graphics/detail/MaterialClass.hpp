#pragma once

#include <Alpha/Engine/Material.hpp>
#include <Alpha/Contracts/ComponentView.hpp>
#if !ALPHA_PS1
#include <span>
#include <string_view>
#else
#include <new>
#endif

namespace Alpha::Engine::detail {

template<auto P> concept ConstantText = std::is_pointer_v<decltype(P)> &&
#if ALPHA_PS1
    requires { typename std::integral_constant<char, (*P)[0]>; };
#else
    std::is_convertible_v<decltype(*P), std::string_view> &&
    requires { typename std::integral_constant<unsigned, static_cast<unsigned>(std::string_view{*P}.size())>; };
#endif

template<class T> concept MaterialClass = requires { requires ConstantText<&T::shader>; };

template<MaterialClass T> const Material& classMaterial() {
    auto make = [] {
        Material m;
        m.shader = T::shader;
        if constexpr (requires { requires ConstantText<&T::blend>; }) m.blend = T::blend;
        if constexpr (requires { requires ConstantText<&T::filter>; }) m.filter = T::filter;
        if constexpr (requires { requires ConstantText<&T::texture>; }) m.texture = T::texture;
        if constexpr (requires { requires ConstantText<&T::source>; }) m.source = T::source;
        if constexpr (requires { std::integral_constant<RasterState, T::state>{}; }) m.state = T::state;
#if !ALPHA_PS1
        m.components.emplace_back(componentType<T>);
        if constexpr (requires {
            requires std::is_pointer_v<decltype(&T::variants)>;
            std::span<const MaterialVariant>{T::variants};
        })
            m.variants.assign(T::variants.begin(), T::variants.end());
#endif
        return m;
    };
#if ALPHA_PS1
    alignas(Material) static unsigned char bytes[sizeof(Material)];
    static const auto* selection = ::new (bytes) Material(make());
    return *selection;
#else
    static const Material selection = make();
    return selection;
#endif
}
}
