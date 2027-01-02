#pragma once

#include <Alpha/Contracts/Reflection.hpp>
#include <string_view>
#include <type_traits>

namespace Alpha::Engine::Authoring {
template<class T> consteval std::string_view componentGroup() {
    if constexpr (requires {
        &T::editorGroup;
#if ALPHA_HAS_STATIC_REFLECTION
        requires std::meta::is_static_member(^^T::editorGroup) && std::meta::is_variable(^^T::editorGroup);
#else
        requires !std::is_member_pointer_v<decltype(&T::editorGroup)>;
#endif
        // A constexpr string_view can still point at mutable storage.
        requires std::bool_constant<!std::string_view{T::editorGroup}.contains('\0')>::value;
    }) {
        constexpr std::string_view label{T::editorGroup};
        constexpr std::string_view spaces = " \t\n\r\f\v";
        constexpr auto first = label.find_first_not_of(spaces);
        if constexpr (first != label.npos)
            return label.substr(first, label.find_last_not_of(spaces) - first + 1);
    }
    return {};
}
}
