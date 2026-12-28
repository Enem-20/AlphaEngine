#pragma once

#include <algorithm>
#include <array>

namespace Editor::Palette {
enum Role : unsigned {
    background = 0x1000000, panel, button, hover, accent, selection, section,
    border, field, surface, inset, divider, focus,
    text, heading, secondary, muted, disabled, success, warning, error,
    axisX, axisY, axisZ, graphEntry, match,
    codeComment, codeString, codeNumber, codeKeyword, codeProperty, codeType, codeFunction, codeText,
    end
};

inline constexpr unsigned handle = 0xf2d5ae;
inline constexpr unsigned activeHandle = 0xe29a62;
using Accents = std::array<unsigned, end - axisX>;
inline constexpr Accents darkAccents{
    0xdf8475, 0xa0c482, 0x8db4d4, 0x424b39, 0x695428,
    0x82a579, 0xe6ac88, 0xb7d69a, 0x84b9ed, 0x9cdcfe, 0x63d0b6, 0xe7d394, 0xd6d6d6
};

// Keep Colors and Surface binary-compatible with already loaded game modules.
enum Syntax : unsigned {
    codeParameter = end + 1, codeNamespace, codeConstant, codeMacro, codeReference, syntaxEnd
};
using SyntaxColors = std::array<unsigned, syntaxEnd - codeParameter>;
inline constexpr SyntaxColors darkSyntax{0xd7b7eb, 0x93c6c1, 0xc6d99c, 0xe8a899, 0x8fd6ce};
inline constexpr SyntaxColors lightSyntax{0x714284, 0x226261, 0x3c612c, 0x923a31, 0x00675c};

class Colors {
    std::array<unsigned, end - background> values{};

  public:
    constexpr Colors(const std::array<unsigned, axisX - background>& chrome, const Accents& accents = darkAccents) {
        auto split = std::copy(chrome.begin(), chrome.end(), values.begin());
        std::copy(accents.begin(), accents.end(), split);
    }
    constexpr unsigned& operator[](Role role) { return values[role - background]; }
    constexpr unsigned operator[](Role role) const { return values[role - background]; }
    constexpr unsigned resolve(unsigned color) const {
        if (color >= codeParameter && color < syntaxEnd) {
            const auto& syntax = ((*this)[inset] >> 8 & 255) >= 128 ? lightSyntax : darkSyntax;
            return syntax[color - codeParameter];
        }
        return color >= background && color < end ? values[color - background] : color;
    }
};

inline constexpr Colors walnut{{
    0x292624, 0x34302d, 0x46403b, 0x554b43, 0x794b36, 0x543c30, 0x443831,
    0x1c1a19, 0x221f1d, 0x2e2b28, 0x252321, 0x5a5048, 0xc99c78,
    0xeee7df, 0xe4c6a4, 0xcfc2b6, 0xb6aca2, 0xa49a91, 0xb4c7a0, 0xe6bc83, 0xf0a393
}};
}
