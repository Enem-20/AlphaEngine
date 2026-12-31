#include "CppScanner.hpp"

#include <array>
#include <limits>

namespace Editor {
using namespace cpp;
namespace {
struct Scope {
    char close{};
    unsigned open{};
    Kind role{Kind::Variable}, pending{}, declaration{};
    View record{}, pendingName{};
    bool alias{};
};

using History = std::array<Part, 6>;

bool typeBefore(const History& prev, unsigned i) {
    while (i + 1 < prev.size() && prev[i].text == "::" && prev[i + 1].name) i += 2;
    const auto first = i;
    while (i < prev.size()) {
        const auto s = prev[i].text;
        if (s != "*" && s != "&" && s != "&&" && s != "..." && s != "const" && s != "volatile") break;
        ++i;
    }
    if (i == prev.size()) return false;
    const auto s = prev[i].text;
    if (s == ">") return std::find_if(prev.begin() + i, prev.end(), [](const Part& p) {
        return p.text == "<";
    }) != prev.end();
    if (prev[i].name) {
        if (i == first || i + 1 == prev.size()) return true;
        const auto before = prev[i + 1].text;
        return before != "return" && before != "co_return" && before != "=";
    }
    static constexpr View types[]{"auto", "bool", "char", "char8_t", "char16_t", "char32_t", "double",
                                  "float", "int", "long", "short", "signed", "unsigned", "void", "wchar_t"};
    return std::ranges::find(types, s) != std::end(types);
}

// A call or member access is a reference. Mark a declarator only when there
// is evidence of a type or an explicit declaration in this syntactic scope.
Kind identify(const Scope& scope, const History& prev, View name, View next) {
    const auto p = prev[0].text, q = prev[1].text;
    if ((p == ")" || p == "]") && scope.pending != Kind::Unknown && scope.pendingName.empty())
        return scope.pending;
    if (p == "namespace" && q != "using") return Kind::Namespace;
    if (p == "concept") return Kind::Interface;
    if (p == "using" && next == "=") return Kind::Type;
    if (p == "enum" || (q == "enum" && (p == "class" || p == "struct"))) return Kind::Enum;
    if (((p == "class" || p == "typename") && (q == "<" || q == ",")) ||
        (p == "..." && (q == "class" || q == "typename"))) return Kind::TypeParameter;
    if (p == "class") return Kind::Class;
    if (p == "struct" || p == "union") return Kind::Struct;
    if (p == "::" && prev[1].kind == Kind::Namespace) return Kind::Namespace;
    if (scope.role == Kind::EnumMember && (p == "{" || p == ",")) return Kind::EnumMember;
    if (scope.close == ']' && scope.role == Kind::Variable && (p == "[" || p == ",")) return Kind::Variable;
    if (p == "." || p == "->" || scope.role == Kind::Unknown) return Kind::Unknown;
    if (scope.close == ')' && scope.role == Kind::Variable && next == ")") return Kind::Unknown;

    const bool qualified = p == "::";
    if (next == "(") {
        if ((scope.role == Kind::Field && name == scope.record) || (qualified && name == q))
            return Kind::Constructor;
        if (typeBefore(prev, qualified ? 2 : 0))
            return scope.role == Kind::Field || qualified ? Kind::Method : Kind::Function;
        return Kind::Unknown;
    }
    if (next != "=" && next != "{" && next != ";" && next != "," && next != ")" &&
        next != "[" && next != ":") return Kind::Unknown;
    if (p == "," && scope.role != Kind::Parameter && scope.declaration != Kind::Unknown)
        return scope.declaration;
    if (!typeBefore(prev, qualified ? 2 : 0)) return Kind::Unknown;
    if (scope.alias) return Kind::Type;
    if (scope.role == Kind::Variable && q == "constexpr") return Kind::Constant;
    return scope.role;
}

Scope nested(const Scope& outer, const History& prev, const Part& part) {
    const auto p = prev[0].text;
    if (part.text == "{") {
        if (outer.pending == Kind::Enum || p == "enum") return {'}', part.begin, Kind::EnumMember};
        if (outer.pending == Kind::Struct || outer.pending == Kind::Class)
            return {'}', part.begin, Kind::Field, {}, {}, outer.pendingName};
        return {'}', part.begin};
    }
    if (part.text == "[") {
        const bool binding = p == "auto" || ((p == "&" || p == "&&") && prev[1].text == "auto");
        return {']', part.begin, binding ? Kind::Variable : Kind::Unknown};
    }
    const auto kind = prev[0].kind;
    const bool params = kind == Kind::Function || kind == Kind::Method || kind == Kind::Constructor ||
                        p == "]" || p == "catch" || p == "requires";
    const bool control = p == "for" || p == "if" || p == "switch" || p == "while";
    return {')', part.begin, params ? Kind::Parameter : control ? Kind::Variable : Kind::Unknown};
}
}

CppSymbols::CppSymbols(std::string_view source) {
    constexpr unsigned limit = 32 * 1024;
    if (source.size() > std::numeric_limits<unsigned>::max()) {
        limited = true;
        return;
    }
    Scanner scan{source, this};
    if (source.starts_with("\xef\xbb\xbf")) scan.at = 3;
    History prev{};
    std::vector<Scope> scopes(1);
    for (auto part = scan.next(); !part.text.empty();) {
        const auto next = scan.next();
        auto& scope = scopes.back();
        if (part.name) {
            if (tokens.size() == limit) {
                limited = true;
                return;
            }
            if (!part.directive) part.kind = identify(scope, prev, part.text, next.text);
            tokens.push_back({part.begin, part.begin + unsigned(part.text.size()), part.kind});
        }
        if (!part.directive) {
            const auto s = part.text;
            if (part.kind == Kind::Struct || part.kind == Kind::Class || part.kind == Kind::Enum) {
                scope.pending = part.kind;
                scope.pendingName = s;
            } else if ((s == "alignas" || s == "[") && (prev[0].text == "struct" || prev[0].text == "class")) {
                scope.pending = prev[0].text == "struct" ? Kind::Struct : Kind::Class;
                scope.pendingName = {};
            }
            if (part.kind == Kind::Variable || part.kind == Kind::Field || part.kind == Kind::Constant)
                scope.declaration = part.kind;
            else if (s == "typedef") scope.alias = true;
            else if (s == ";") {
                scope.pending = scope.declaration = Kind::Unknown;
                scope.alias = false;
            } else if (s == "(" || s == "[" || s == "{") {
                if (scopes.size() >= limit) {
                    limited = true;
                    return;
                }
                const auto child = nested(scope, prev, part);
                if (s == "{") scope.pending = Kind::Unknown;
                scopes.push_back(child);
            } else if (s == ")" || s == "]" || s == "}") {
                if (scope.close != s.front() && !scan.conditional) scan.issue(part.begin, "Unexpected closing delimiter");
                if (scopes.size() > 1) scopes.pop_back();
            }
            std::move_backward(prev.begin(), prev.end() - 1, prev.end());
            prev[0] = part;
        }
        part = next;
    }
    // Conditional branches can have intentionally different brace depths.
    if (!scan.conditional)
        for (std::size_t i = 1; i < scopes.size(); ++i) scan.issue(scopes[i].open, "Unclosed delimiter");
}
}
