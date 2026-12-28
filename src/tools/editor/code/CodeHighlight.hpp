#pragma once
#include "LspTypes.hpp"
#include "Palette.hpp"
#include <string_view>
#include <vector>

namespace Editor {

// All ranges use UTF-8 byte offsets, including fragments clipped by wrapping
// and horizontal scrolling. Hit testing remains the responsibility of CodeLayout.
class CodeHighlight {
    struct Link {
        std::size_t begin, end;
        bool definition;
    };
    std::vector<Link> links_;
    std::size_t link_{};
    SemanticView tokens_;

    static unsigned ink(const SemanticToken& token, unsigned fallback) {
        using namespace Palette;
        using K = SemanticKind;
        if (token.deprecated) return muted;
        switch (token.kind) {
        case K::Namespace: return codeNamespace;
        case K::Type: case K::TypeParameter: return codeType;
        case K::Parameter: return codeParameter;
        case K::Variable: return token.readonly ? unsigned(codeConstant) : unsigned(codeText);
        case K::Property: return token.readonly ? unsigned(codeConstant) : unsigned(codeProperty);
        case K::EnumMember: return codeConstant;
        case K::Function: case K::Method: return codeFunction;
        case K::Macro: case K::Decorator: return codeMacro;
        case K::Keyword: case K::Modifier: return codeKeyword;
        case K::Comment: return codeComment;
        case K::String: return codeString;
        case K::Number: return codeNumber;
        default: return fallback;
        }
    }
  public:
    void begin(SemanticView tokens) {
        tokens_ = tokens;
        links_.clear();
        link_ = 0;
    }
    void link(std::size_t begin, std::size_t end, bool definition) {
        if (begin < end) links_.push_back({begin, end, definition});
    }
    // Input runs and both sets of ranges are sorted. Only split labels at
    // color changes. A project reference can be part of a quoted string.
    void paint(std::size_t at, int column, std::string_view text, unsigned lexical, auto&& draw) {
        if (tokens_.empty() && link_ == links_.size()) return draw(column, text, lexical);
        const auto end = at + text.size();
        while (at < end) {
            tokens_.skipTo(at);
            while (link_ < links_.size() && links_[link_].end <= at) ++link_;
            auto next = end;
            auto color = lexical;
            if (!tokens_.empty()) {
                const auto& token = tokens_.front();
                if (at < token.begin) next = std::min<std::size_t>(next, token.begin);
                else {
                    next = std::min<std::size_t>(next, token.end);
                    color = ink(token, lexical);
                }
            }
            if (link_ < links_.size() && lexical != Palette::codeComment) {
                const auto& ref = links_[link_];
                if (at < ref.begin) next = std::min(next, ref.begin);
                else {
                    next = std::min(next, ref.end);
                    color = ref.definition ? unsigned(Palette::codeType) : unsigned(Palette::codeReference);
                }
            }
            // Never split a multi-byte character, even on malformed input.
            while (next < end && (text[next - at] & 0xc0) == 0x80) ++next;
            const auto part = text.substr(0, next - at);
            draw(column, part, color);
            if (next == end) break;
            for (unsigned char c : part) column += (c & 0xc0) != 0x80;
            text.remove_prefix(part.size());
            at = next;
        }
    }
};
}
