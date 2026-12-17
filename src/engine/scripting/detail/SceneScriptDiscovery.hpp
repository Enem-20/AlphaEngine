#pragma once

#include <Alpha/Contracts/Reflection.hpp>
#if ALPHA_HAS_STATIC_REFLECTION
#include <string_view>
#include <vector>

namespace Alpha::Engine::detail::scripts {

static consteval void collect(std::meta::info scope, std::string_view file, bool moduleApi,
                              std::vector<std::meta::info>& symbols) {
    using namespace std::meta;
    for (auto member : members_of(scope, access_context::unprivileged())) {
        if (is_namespace(member) && !is_namespace_alias(member)) {
            if (member != (^^std) &&
                !(has_identifier(member) && identifier_of(member).starts_with("__")))
                collect(member, file, moduleApi, symbols);
        } else if (moduleApi && is_type_alias(member) && has_identifier(member) &&
                   source_location_of(member).file_name() == file && is_enum_type(dealias(member))) {
            symbols.push_back(member);
        } else if (has_identifier(member) &&
                   ((is_type(member) && !is_type_alias(member) && is_complete_type(member) &&
                     (is_class_type(member) || is_enum_type(member))) ||
                    (is_function(member) && !is_deleted(member))) &&
                   source_location_of(member).file_name() == file) {
            symbols.push_back(member);
        }
    }
}

static consteval auto discover(std::string_view file, bool moduleApi = false) {
    std::vector<std::meta::info> symbols;
    collect(^^::, file, moduleApi, symbols);
    return std::define_static_array(symbols);
}

}
#endif
