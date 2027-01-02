#pragma once

#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <Alpha/Engine/detail/RecordReflection.hpp>
#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>

namespace Alpha::Engine::Net {

template<class T>
concept NetworkScalar = std::same_as<T, std::remove_cv_t<T>> &&
    (std::integral<T> || std::same_as<T, float> || std::same_as<T, double>) &&
    (sizeof(T) == 1 || sizeof(T) == 2 || sizeof(T) == 4 || sizeof(T) == 8);

#if ALPHA_HAS_STATIC_REFLECTION
namespace reflected_fields {
template<std::meta::info... Members> consteval auto name() {
    std::string path;
    auto append = [&](std::meta::info member) consteval {
        if (!path.empty()) path += '.';
        path += std::meta::identifier_of(member);
    };
    (append(Members), ...);
    return std::define_static_string(path);
}

template<class T, std::meta::info... Path> constexpr void enumerate(auto& visit) {
    using namespace std::meta;
    static constexpr auto members = std::define_static_array(
        nonstatic_data_members_of(^^T, access_context::unprivileged()));
    template for (constexpr auto member : members) {
        if constexpr (is_public(member) && has_identifier(member) && !is_bit_field(member) &&
                      !binary::runtimeField(member)) {
            using Field = [:type_of(member):];
            if constexpr (NetworkScalar<Field>) {
                visit.template operator()<(&[:Path:])..., &[:member:]>(name<Path..., member>());
            } else if constexpr (binary::userRecord<Field>() && std::is_aggregate_v<Field> &&
                                 !std::is_const_v<Field> && !std::is_volatile_v<Field> &&
                                 !requires { Field::fixed_capacity; }) {
                enumerate<Field, Path..., member>(visit);
            }
        }
    }
}
}
#endif

// Both the inspector and the runtime consume the same typed member paths.
// A component may supply a narrower explicit list, also usable on C++23.
template<class T> constexpr void visitNetworkFields(auto&& visit) {
    if constexpr (requires { T::networkFields(visit); }) T::networkFields(visit);
#if ALPHA_HAS_STATIC_REFLECTION
    else reflected_fields::enumerate<T>(visit);
#endif
}
}
#endif
