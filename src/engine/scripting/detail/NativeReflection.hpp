#pragma once

#include <Alpha/Engine/detail/NativeCall.hpp>
#if ALPHA_HAS_STATIC_REFLECTION
#include <Alpha/Engine/Script.hpp>

namespace Alpha::Engine::detail::native {

consteval bool lifecycle(info member) {
    if (!std::meta::has_identifier(member)) return false;
    const auto name = std::meta::identifier_of(member);
    for (auto event : scripts::events)
        if (name == event) return true;
    return false;
}

template<class T, bool script = false, class Visit = std::nullptr_t> consteval auto functions(Visit visit = nullptr) {
    using namespace std::meta;
    static constexpr auto members = std::define_static_array(members_of(^^T, access_context::unprivileged()));
    struct Table {
        std::array<NativeFunction, members.size() * 2> entries{};
        std::size_t used{};
    } table;
    template for (constexpr auto member : members) {
        if constexpr (is_nonstatic_data_member(member) && has_identifier(member) && !is_bit_field(member)) {
            using U = [:type_of(member):];
            if constexpr (supported<U>() && !std::is_reference_v<U>) {
                constexpr auto name = std::define_static_string(identifier_of(member));
                if constexpr (!std::same_as<Visit, std::nullptr_t>) visit.template operator()<member, NativeOp::Get>();
                table.entries[table.used++] = {name, NativeOp::Get, 0,
                    [](const NativeValue*) noexcept { return 0; },
                    [](void* object, const NativeValue*) noexcept {
                        if (!object) return error("Missing native object");
                        return native::value(receiver<T, script>(object)->[:member:]);
                    }};
                if constexpr (!std::is_const_v<U> && !std::same_as<U, std::string_view>) {
                    table.entries[table.used++] = {name, NativeOp::Set, 1,
                        [](const NativeValue* args) noexcept { return args ? cost<U>(*args) : -1; },
                        [](void* object, const NativeValue* args) noexcept -> NativeValue {
                            if (!object || !args || cost<U>(*args) < 0) return error("Invalid field assignment");
                            receiver<T, script>(object)->[:member:] = argument<U>(*args);
                            return {};
                        }};
                }
            }
        } else if constexpr (is_function(member) && (!script || !lifecycle(member))) {
            constexpr auto name = has_identifier(member) ? std::define_static_string(identifier_of(member)) : nullptr;
            constexpr auto entry = function<member, false, script>(name);
            constexpr auto op = entry.op == NativeOp::CheckedMethod ? NativeOp::Method :
                                entry.op == NativeOp::CheckedStatic ? NativeOp::Static : entry.op;
            if constexpr (op == NativeOp::Constructor || op == NativeOp::Method || op == NativeOp::Static) {
                if constexpr (!std::same_as<Visit, std::nullptr_t>) visit.template operator()<member, op>();
                table.entries[table.used++] = entry;
            }
        }
    }
    return table;
}

template<class T, bool script = false> constexpr NativeType describe(const char* fullName) {
    static constexpr auto table = functions<T, script>();
    return {fullName, table.entries.data(), table.used};
}

template<class T> const NativeType& returnedType() noexcept {
    static constexpr auto name = std::define_static_string(std::meta::display_string_of(std::meta::dealias(^^T)));
    static constexpr auto type = describe<T>(name);
    return type;
}

}
#endif
