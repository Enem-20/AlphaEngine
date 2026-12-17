#pragma once

#include <Alpha/Engine/detail/NativeReflection.hpp>
#if ALPHA_HAS_STATIC_REFLECTION
#include <Alpha/Engine/Module.hpp>
#include <algorithm>
#include <charconv>
#include <vector>

namespace Alpha::Engine::detail::metadata {

using std::meta::info;

struct Record {
    std::vector<info> visited;
    std::string values;

    template<class R>
    consteval void result(std::string& out) {
        using Return = std::remove_cvref_t<R>;
        using T = native::Unwrap<Return>;
        if constexpr (native::isResult<Return>) out += '?';
        if constexpr (native::returnedObject<R>()) {
            constexpr auto type = std::meta::dealias(^^T);
            constexpr auto name = std::meta::display_string_of(type);
            out += '@';
            out += name;
            if (std::ranges::find(visited, type) != visited.end()) return;
            visited.push_back(type);
            std::string description = "\nvalue-type\t";
            description += name;
            members<T, true>(description);
            values += description;
        } else if constexpr (native::isResult<Return> && std::is_void_v<T>) {
            out += "boolean";
        } else {
            out += valueType(^^T);
        }
    }

    template<info member>
    consteval void signature(std::string& out, std::string_view name) {
        using namespace std::meta;
        out += name;
        out += '\t';
        if constexpr (is_constructor(member)) out += "object";
        else {
            using R = [:return_type_of(member):];
            result<R>(out);
        }
        parameters(out, member);
    }

    template<class T, bool instance, bool script = false>
    consteval void members(std::string& out) {
        native::functions<T, script>([&]<info member, NativeOp op>() consteval {
            using namespace std::meta;
            if constexpr (op == NativeOp::Get) {
                out += "\nfield\t";
                out += identifier_of(member);
                out += '\t';
                out += valueType(type_of(member));
            } else if constexpr (op == NativeOp::Method) {
                out += "\nmethod\t";
                signature<member>(out, identifier_of(member));
            } else if constexpr (!instance && op == NativeOp::Static) {
                out += "\nstatic\t";
                signature<member>(out, identifier_of(member));
            } else if constexpr (!instance && op == NativeOp::Constructor) {
                out += "\nconstructor\t";
                signature<member>(out, "new");
            }
        });
    }
};

template<class T, bool component = false, bool script = false>
consteval const char* recordType(std::string_view name) {
    std::string out = component ? "AlphaAPI1:component\t" : "AlphaAPI1:type\t";
    out += name;
    if constexpr (component && !script && requires { typename std::integral_constant<std::size_t,
            std::char_traits<char>::length(componentName<T>())>; }) {
        std::string_view key(componentName<T>());
        if (key.find_first_of("\t\n\r") == key.npos) {
            out += '\t';
            for (char c : key) out += c;
        }
    }
    Record record;
    record.members<T, component, script>(out);
    out += record.values;
    return std::define_static_string(out);
}

template<info symbol>
consteval const char* record(std::string_view name) {
    using namespace std::meta;
    if constexpr (is_function(symbol)) {
        std::string out = "AlphaAPI1:function\t";
        Record description;
        description.signature<symbol>(out, name);
        out += description.values;
        return std::define_static_string(out);
    } else if constexpr (is_enum_type(symbol)) {
        std::string out = "AlphaAPI1:enum\t";
        out += name;
        static constexpr auto values = std::define_static_array(enumerators_of(symbol));
        template for (constexpr auto item : values) {
            out += "\nvalue\t";
            out += identifier_of(item);
            out += '\t';
            char digits[32];
            auto result = std::to_chars(digits, digits + sizeof(digits), +std::to_underlying([:item:]));
            out.append(digits, result.ptr);
        }
        return std::define_static_string(out);
    } else {
        using T = [:symbol:];
        return recordType<T>(name);
    }
}

}
#endif
