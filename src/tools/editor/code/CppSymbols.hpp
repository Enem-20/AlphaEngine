#pragma once

#include "LspTypes.hpp"

namespace Editor {
// Source is borrowed only during scanning. Tokens use half-open UTF-8 byte ranges.
class CppSymbols {
public:
    struct Token {
        unsigned begin, end;
        CodeKind kind;
    };
    std::vector<Token> tokens;
    std::vector<LspIssue> issues;
    bool limited{};

    explicit CppSymbols(std::string_view source);
};
}
