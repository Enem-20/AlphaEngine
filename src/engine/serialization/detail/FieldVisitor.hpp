#pragma once

#include <Alpha/Contracts/Reflection.hpp>
#if !ALPHA_HAS_STATIC_REFLECTION
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/Module.hpp>
#endif
#include <concepts>
#include <optional>
#include <string_view>

namespace Alpha::Engine { struct Texture; }

namespace Alpha::Engine::detail {

template<class T> constexpr void visitFields(auto&& visit) {
#if ALPHA_HAS_STATIC_REFLECTION
    using namespace std::meta;
    static constexpr auto fields = std::define_static_array(
        nonstatic_data_members_of(^^T, access_context::unprivileged()));
    template for (constexpr auto field : fields) {
        // The immutable GPU mip chain is runtime storage, outside the asset schema.
        if constexpr (is_public(field) && has_identifier(field) && !is_bit_field(field) &&
                      !(std::same_as<T, Texture> && identifier_of(field) == "mips"))
            visit.template operator()<&[:field:]>(std::define_static_string(identifier_of(field)));
    }
#else
#include <Alpha/Engine/detail/VisitFields.inc>
#endif
}

template<class T> constexpr void visitEnumerators(auto&& visit) {
#if ALPHA_HAS_STATIC_REFLECTION
    static constexpr auto values = std::define_static_array(std::meta::enumerators_of(^^T));
    template for (constexpr auto value : values)
        visit.template operator()<([:value:])>(std::define_static_string(std::meta::identifier_of(value)));
#else
#include <Alpha/Engine/detail/VisitEnumerators.inc>
#endif
}

template<class T> constexpr std::optional<T> lowerCamelEnum(std::string_view text) {
    if (text.empty()) return {};
    std::optional<T> result;
    visitEnumerators<T>([&]<T value>(std::string_view name) {
        const auto first = name.front();
        const auto lower = first >= 'A' && first <= 'Z' ? first + ('a' - 'A') : first;
        if (text.front() == lower && text.substr(1) == name.substr(1)) result = value;
    });
    return result;
}

}
