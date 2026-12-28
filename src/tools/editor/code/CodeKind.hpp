#pragma once

#include <cstdint>
#include <string_view>

namespace Editor {
// Values 1..25 match LSP CompletionItemKind. The remaining kinds are editor-specific.
enum class CodeKind : std::uint8_t {
    Unknown, Text, Method, Function, Constructor, Field, Variable, Class, Interface, Module,
    Property, Unit, Value, Enum, Keyword, Snippet, Color, File, Reference, Folder, EnumMember,
    Constant, Struct, Event, Operator, TypeParameter,
    Type, Namespace, Component, Widget, Screen, Style, Parameter, Macro
};

constexpr CodeKind completionKind(int number) {
    return number >= 1 && number <= int(CodeKind::TypeParameter) ? CodeKind(number) : CodeKind::Unknown;
}
constexpr std::string_view kindName(CodeKind kind) {
    constexpr std::string_view names[]{
        "Identifier", "Text", "Method", "Function", "Constructor", "Field", "Variable", "Class", "Interface",
        "Module", "Property", "Unit", "Value", "Enum", "Keyword", "Snippet", "Color", "File", "Reference",
        "Folder", "Enum member", "Constant", "Struct", "Event", "Operator", "Type param",
        "Type", "Namespace", "Component", "Widget", "Screen", "Style", "Parameter", "Macro"
    };
    static_assert(sizeof(names) / sizeof(*names) == int(CodeKind::Macro) + 1);
    return names[unsigned(kind)];
}

// A lexical fallback while the language server is starting. Only run at dictionary
// construction time, never rescan the document for each visible completion.
constexpr CodeKind localKind(std::string_view source, std::size_t first, std::size_t last, bool lua) {
    auto line = source.substr(0, first);
    line = line.substr(0, line.find_last_not_of(" \t") + 1);
    const auto previous = line.substr(line.find_last_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") + 1);
    if (lua) {
        if (previous == "function") return CodeKind::Function;
        if (previous == "local") return CodeKind::Variable;
    } else {
        if (previous == "class") return CodeKind::Class;
        if (previous == "struct") return CodeKind::Struct;
        if (previous == "enum") return CodeKind::Enum;
        if (previous == "namespace") return CodeKind::Namespace;
        if (previous == "define") return CodeKind::Macro;
        if (previous == "using" || previous == "typename") return CodeKind::Type;
    }
    const auto next = source.find_first_not_of(" \t", last);
    if (next == source.npos) return CodeKind::Unknown;
    if (source[next] == '(') return line.ends_with('.') || line.ends_with("->") ||
        (lua && line.ends_with(':')) ? CodeKind::Method : CodeKind::Function;
    if (line.ends_with('.') || line.ends_with("->")) return CodeKind::Field;
    if (source[next] == '=' && !source.substr(next).starts_with("==")) return CodeKind::Variable;
    if (!lua && !previous.empty() && previous != "return" && std::string_view(";,){[").contains(source[next]))
        return CodeKind::Variable;
    return CodeKind::Unknown;
}
}
