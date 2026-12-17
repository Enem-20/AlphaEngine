#pragma once

#include <Alpha/Contracts/Reflection.hpp>
#include <vector>

class ResourceManager;

namespace Alpha::Engine {

class Shared;

namespace detail {

#if ALPHA_HAS_STATIC_REFLECTION
namespace access {
using namespace std::meta;

consteval bool within(info type, info scope) {
    while (has_parent(type)) {
        type = parent_of(type);
        if (type == scope) return true;
    }
    return false;
}

struct Layout {
    std::vector<info> scanned;
    std::vector<info> targets;

    consteval void use(info type) {
        type = dealias(remove_all_extents(type));
        if (is_same_type(remove_cv(type), ^^Shared)) return;
        if (!is_object_type(type)) type = ^^void;
        const auto key = remove_cv(type);
        auto slot = targets.size();
        for (std::size_t i = 0; i < targets.size(); ++i) {
            if (!is_same_type(remove_cv(targets[i]), key)) continue;
            if (!is_const_type(targets[i]) || is_const_type(type)) return;
            slot = i;
            break;
        }
        if (slot == targets.size()) targets.push_back(type);
        else targets[slot] = type;
        if (is_class_type(key) && is_complete_type(key) &&
            !within(key, ^^std) && !within(key, ^^Alpha::Engine) && !is_same_type(key, ^^::ResourceManager)) {
            for (auto base : bases_of(key, access_context::unchecked()))
                use(is_const_type(type) ? add_const(type_of(base)) : type_of(base));
        }
    }

    consteval void scan(info declared) {
        if (is_reference_type(declared)) {
            declared = remove_reference(declared);
            use(declared);
        }
        auto type = dealias(remove_cv(declared));
        if (is_array_type(type)) return scan(remove_all_extents(type));
        if (!is_class_type(type) && !is_union_type(type) && !is_pointer_type(type)) return;
        for (auto prior : scanned) if (prior == type) return;
        scanned.push_back(type);
        if (is_pointer_type(type)) {
            use(remove_pointer(type));
            return scan(remove_pointer(type));
        }
        if (within(type, ^^Alpha::Engine) || is_same_type(type, ^^::ResourceManager)) return;
        if (within(type, ^^std)) {
            if (!has_template_arguments(type)) {
                if (has_identifier(type) && identifier_of(type) == "any") use(^^void);
                return;
            }
            const auto name = identifier_of(template_of(type));
            const auto args = template_arguments_of(type);
            if (name == "function" || name == "move_only_function" || name == "function_ref" ||
                name == "copyable_function") return use(^^void);
            if (name == "basic_string") return;
            if (name == "shared_ptr" || name == "weak_ptr" || name == "reference_wrapper" ||
                name == "span" || name == "basic_string_view") {
                use(name == "basic_string_view" ? add_const(args.front()) : args.front());
            }
            for (auto arg : args) if (is_type(arg)) scan(arg);
            return;
        }
        if (!is_complete_type(type)) return;
        constexpr auto unchecked = access_context::unchecked();
        for (auto base : bases_of(type, unchecked)) scan(type_of(base));
        for (auto member : nonstatic_data_members_of(type, unchecked)) scan(type_of(member));
        for (auto member : static_data_members_of(type, unchecked)) {
            auto field = type_of(member);
            if (!is_reference_type(field) && !is_const_type(field) && !has_thread_storage_duration(member))
                use(field);
            scan(field);
        }
    }
};

consteval auto describe(info root) {
    Layout layout;
    layout.scan(root);
    return std::define_static_array(layout.targets);
}
}
#endif

template<class T> consteval const char* scriptAccessName() {
#if ALPHA_HAS_STATIC_REFLECTION
    using namespace std::meta;
    return std::define_static_string(display_string_of(dealias(remove_cvref(^^T))));
#else
    return "";
#endif
}

template<class T>
void scriptAccess(void* context, void (*visit)(void*, const char*, bool) noexcept) noexcept {
#if ALPHA_HAS_STATIC_REFLECTION
    static constexpr auto targets = access::describe(^^T);
    template for (constexpr auto type : targets) {
        if constexpr (std::meta::is_void_type(type)) visit(context, "", true);
        else {
            using Target = [:type:];
            visit(context, scriptAccessName<Target>(), !std::meta::is_const_type(type));
        }
    }
#else
    visit(context, "*native*", true);
#endif
}
}
}
