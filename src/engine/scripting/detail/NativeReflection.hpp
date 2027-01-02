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
                table.entries[table.used++] = {name, NativeOp::Get, 0, scoreArguments<>,
                    [](void* object, const NativeValue*) noexcept {
                        if (!object) return error("Missing native object");
                        return native::value(receiver<T, script>(object)->[:member:]);
                    }};
                if constexpr (!std::is_const_v<U> && !std::same_as<U, std::string_view>) {
                    table.entries[table.used++] = {name, NativeOp::Set, 1, scoreArguments<U>,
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

// The two slots per member are scratch space for discovery only.
template<class T, bool script = false> inline constexpr auto functionTable = [] consteval {
    constexpr auto found = functions<T, script>();
    std::array<NativeFunction, found.used> entries{};
    for (std::size_t i = 0; i < found.used; ++i) entries[i] = found.entries[i];
    return entries;
}();

template<class T, bool script = false> constexpr NativeType describe(const char* fullName) {
    constexpr auto& table = functionTable<T, script>;
    return {fullName, table.data(), table.size()};
}

template<class T> const NativeType& returnedType() noexcept {
    static constexpr auto name = std::define_static_string(std::meta::display_string_of(std::meta::dealias(^^T)));
    static constexpr auto type = describe<T>(name);
    return type;
}

}
#endif
