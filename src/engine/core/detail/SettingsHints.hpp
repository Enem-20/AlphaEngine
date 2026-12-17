#pragma once

#if ALPHA_DOCUMENT_FORMATS
#include <Alpha/Engine/Document.hpp>

namespace Alpha::Engine::detail {

inline constexpr std::string_view settingsHintTag = "-- AlphaLuaSettings1\n";

template<class T, class... Parents>
consteval std::string settingsType() {
    if constexpr (std::same_as<T, bool>) return "boolean";
    else if constexpr (std::integral<T> || std::is_enum_v<T>) return "integer";
    else if constexpr (std::floating_point<T>) return "number";
    else if constexpr (std::same_as<T, std::string>) return "string";
    else if constexpr (std::same_as<T, Value>) return "any";
    else if constexpr ((std::same_as<T, Parents> || ...)) return "table";
    else if constexpr (document::StringMap<T>)
        return "table<string, " + settingsType<typename T::mapped_type, T, Parents...>() + ">";
    else if constexpr (binary::instanceOf<T, std::optional>)
        return settingsType<typename T::value_type, T, Parents...>() + "?";
    else if constexpr (std::is_bounded_array_v<T>)
        return settingsType<std::remove_extent_t<T>, T, Parents...>() + "[]";
    else if constexpr (binary::array<T> || binary::instanceOf<T, std::vector> || binary::set<T>)
        return settingsType<typename T::value_type, T, Parents...>() + "[]";
    else if constexpr (binary::reflected<T>) {
        std::string result = "{ ";
        static constexpr auto members = binary::reflectedMembers<T>();
        template for (constexpr auto member : members) {
            using Field = [:std::meta::type_of(member):];
            if (result.size() > 2) result += ", ";
            result += std::meta::identifier_of(member);
            result += ": ";
            result += settingsType<std::remove_cv_t<Field>, T, Parents...>();
        }
        return result + " }";
    } else return "table";
}

template<class T>
consteval const char* settingsHints(const char* name) {
    std::string record(settingsHintTag);
    record += "---@field ";
    record += name;
    record += ' ';
    record += settingsType<T>();
    record += '\n';
    return std::define_static_string(record);
}

}
#endif
