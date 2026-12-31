#pragma once
#include "CppSymbols.hpp"

namespace Editor::cpp {
using Kind = CodeKind;
using View = std::string_view;

constexpr bool digit(char c) { return c >= '0' && c <= '9'; }
constexpr bool letter(unsigned char c) {
    return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c >= 128;
}

constexpr bool keyword(View word) {
    static constexpr View words[]{
        "alignas", "alignof", "and", "and_eq", "asm", "auto", "bitand", "bitor", "bool", "break",
        "case", "catch", "char", "char16_t", "char32_t", "char8_t", "class", "co_await", "co_return",
        "co_yield", "compl", "concept", "const", "const_cast", "consteval", "constexpr", "constinit",
        "continue", "contract_assert", "decltype", "default", "delete", "do", "double", "dynamic_cast", "else", "enum",
        "explicit", "export", "extern", "false", "final", "float", "for", "friend", "goto", "if",
        "import", "inline", "int", "long", "module", "mutable", "namespace", "new", "noexcept", "not",
        "not_eq", "nullptr", "operator", "or", "or_eq", "override", "private", "protected", "public",
        "register", "reinterpret_cast", "requires", "return", "short", "signed", "sizeof", "static",
        "static_assert", "static_cast", "struct", "switch", "template", "this", "thread_local", "throw",
        "true", "try", "typedef", "typeid", "typename", "union", "unsigned", "using", "virtual", "void",
        "volatile", "wchar_t", "while", "xor", "xor_eq"};
    static_assert(std::ranges::is_sorted(words));
    return std::ranges::binary_search(words, word);
}

struct Part {
    View text;
    unsigned begin{};
    bool name{}, directive{};
    Kind kind{};
};

struct Scanner {
    View source;
    CppSymbols* result{};
    std::size_t at{};
    bool directive{}, define{}, conditional{};

    void issue(std::size_t start, View message) {
        if (!result) return;
        if (result->issues.size() >= 16) {
            result->limited = true;
            return;
        }
        auto pos = lspPosition(source, start);
        result->issues.push_back({{pos, {pos.line, pos.character + 1}}, std::string(message)});
    }

    void line() {
        do {
            at = source.find('\n', at);
            if (at == source.npos) {
                at = source.size();
                return;
            }
            const auto end = at && source[at - 1] == '\r' ? at - 1 : at;
            if (!end || source[end - 1] != '\\') return;
            ++at;
        } while (at < source.size());
    }

    void literal(bool raw) {
        const auto start = at;
        const auto quote = source[at++];
        if (raw) {
            const auto size = source.substr(at, 17).find('(');
            if (size != source.npos) {
                const auto terminator = ")" + std::string(source.substr(at, size)) + "\"";
                const auto end = source.find(terminator, at + size + 1);
                if (end != source.npos) {
                    at = end + terminator.size();
                    return;
                }
                at = source.size();
            }
        }
        while (at < source.size() && source[at] != '\n') {
            if (source[at++] == quote) return;
            if (source[at - 1] == '\\' && at < source.size())
                at += source.substr(at).starts_with("\r\n") ? 2 : 1;
        }
        issue(start, "Unterminated literal");
    }

    Part next() {
        while (at < source.size()) {
            const auto start = at;
            const auto tail = source.substr(at);
            const char c = tail.front();
            if (c == '\n') directive = define = false;
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f') {
                ++at;
                continue;
            }
            if (tail.starts_with("\\\n") || tail.starts_with("\\\r\n")) {
                at += tail[1] == '\r' ? 3 : 2;
                continue;
            }
            if (tail.starts_with("//")) {
                line();
                continue;
            }
            if (tail.starts_with("/*")) {
                const auto end = source.find("*/", at + 2);
                if (end == source.npos) {
                    issue(at, "Unterminated block comment");
                    return {};
                }
                at = end + 2;
                continue;
            }
            if (c == '#' && !directive) {
                ++at;
                while (at < source.size() && (source[at] == ' ' || source[at] == '\t')) ++at;
                const auto first = at;
                while (at < source.size() && letter(source[at])) ++at;
                const auto command = source.substr(first, at - first);
                directive = true;
                define = command == "define";
                conditional |= command.starts_with("if");
                if (!define && !command.starts_with("if") && command != "elif" && command != "undef") line();
                continue;
            }
            if (letter(c)) {
                do ++at; while (at < source.size() && (letter(source[at]) || digit(source[at])));
                const auto word = source.substr(start, at - start);
                const bool raw = word == "R" || word == "LR" || word == "uR" || word == "UR" || word == "u8R";
                const bool prefix = raw || word == "L" || word == "u" || word == "U" || word == "u8";
                if (!prefix || at == source.size() || (source[at] != '"' && source[at] != '\'')) {
                    const bool name = !keyword(word) && !(directive && word == "defined");
                    const auto kind = define ? Kind::Macro : Kind::Unknown;
                    define = false;
                    return {word, unsigned(start), name, directive, kind};
                }
                literal(raw);
            } else if (c == '"' || c == '\'') literal(false);
            else if (digit(c)) {
                do ++at; while (at < source.size() && (letter(source[at]) || digit(source[at]) ||
                    source[at] == '\'' || source[at] == '.'));
            } else {
                at += tail.starts_with("...") ? 3 : tail.starts_with("::") || tail.starts_with("->") ||
                    tail.starts_with("&&") || tail.starts_with("==") ? 2 : 1;
            }
            // A user-defined literal suffix is part of the literal.
            if (source[at - 1] == '"' || source[at - 1] == '\'')
                while (at < source.size() && (letter(source[at]) || digit(source[at]))) ++at;
            return {source.substr(start, at - start), unsigned(start), false, directive};
        }
        return {};
    }
};

}
