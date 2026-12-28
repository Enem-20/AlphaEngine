#pragma once
#include "CodeKind.hpp"

#include <algorithm>
#include <compare>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Editor {
struct LspPosition {
    unsigned line{}, character{};
    auto operator<=>(const LspPosition&) const = default;
};
struct LspRange {
    LspPosition start, end;
};
struct LspEdit {
    std::filesystem::path path;
    LspRange range;
    std::string text;
};

// LSP offsets are UTF-16 code units, editor selections are UTF-8 byte offsets.
inline std::optional<std::size_t> lspOffset(std::string_view source, LspPosition pos) {
    std::size_t i = 0;
    for (unsigned n = 0; n < pos.line; ++n) {
        i = source.find('\n', i);
        if (i == source.npos) return {};
        ++i;
    }
    while (pos.character) {
        if (i == source.size() || source[i] == '\r' || source[i] == '\n') return {};
        const auto c = static_cast<unsigned char>(source[i++]);
        const unsigned units = c >= 0xf0 ? 2 : 1;
        if (pos.character < units) return {};
        pos.character -= units;
        while (i < source.size() && (source[i] & 0xc0) == 0x80) ++i;
    }
    return i;
}

inline LspPosition lspPosition(std::string_view source, std::size_t byte) {
    LspPosition pos{};
    for (unsigned char c : source.substr(0, byte)) {
        if (c == '\n') {
            ++pos.line;
            pos.character = 0;
        } else if (c != '\r' && (c & 0xc0) != 0x80)
            pos.character += c >= 0xf0 ? 2 : 1;
    }
    return pos;
}

struct LspLocation {
    std::filesystem::path path;
    LspRange range;
};
struct LspIssue {
    LspRange range;
    std::string message;
    bool warning{};
    std::string diagnostic{};
};
struct CodeSuggestion {
    std::string text, detail;
    std::optional<LspRange> range;
    std::vector<LspEdit> imports{};
    CodeKind kind{};
};
struct CodeFix {
    std::string title;
    std::vector<LspEdit> edits;
    bool preferred{};
};
struct TypeHint {
    LspPosition at;
    std::string label;
};
enum class SemanticKind : std::uint8_t {
    Namespace, Type, TypeParameter, Parameter, Variable, Property, EnumMember, Function, Method,
    Macro, Keyword, Modifier, Comment, String, Number, Operator, Decorator, Unknown
};
struct SemanticToken {
    unsigned begin{}, end{};
    SemanticKind kind{SemanticKind::Unknown};
    bool readonly{}, declaration{}, deprecated{};
    bool operator==(const SemanticToken&) const = default;
};
inline std::span<const SemanticToken> semanticRange(std::span<const SemanticToken> tokens,
                                                    std::size_t begin, std::size_t end) {
    if (begin >= end) return {};
    auto first = std::ranges::upper_bound(tokens, begin, {}, &SemanticToken::end);
    auto last = std::ranges::lower_bound(first, tokens.end(), end, {}, &SemanticToken::begin);
    return {first, last};
}
struct SemanticSlice {
    std::span<const SemanticToken> tokens;
    std::ptrdiff_t shift{};
    std::size_t begin() const { return tokens.front().begin + shift; }
    std::size_t end() const { return tokens.back().end + shift; }
    auto after(std::size_t at) const {
        return std::ranges::upper_bound(tokens, at, {}, [&](auto& token) { return token.end + shift; });
    }
};
class SemanticView {
    SemanticSlice current_;
    std::span<const SemanticSlice> rest_;
    std::size_t end_{std::string_view::npos};

    void select(std::size_t at) {
        auto next = std::ranges::upper_bound(rest_, at, {}, &SemanticSlice::end);
        if (next == rest_.end()) {
            current_ = {};
            rest_ = {};
            return;
        }
        current_ = *next;
        rest_ = {next + 1, rest_.end()};
    }

  public:
    SemanticView() = default;
    SemanticView(std::span<const SemanticToken> tokens) : current_{tokens} {}
    SemanticView(std::span<const SemanticSlice> slices, std::size_t begin, std::size_t end)
        : end_(end) {
        if (begin >= end) return;
        rest_ = slices;
        skipTo(begin);
    }
    bool empty() const { return current_.tokens.empty() || current_.begin() >= end_; }
    SemanticToken front() const {
        auto token = current_.tokens.front();
        token.begin += current_.shift;
        token.end += current_.shift;
        return token;
    }
    void skipTo(std::size_t at) {
        if (current_.tokens.empty() || current_.end() <= at) select(at);
        auto& tokens = current_.tokens;
        if (tokens.empty() || std::size_t(tokens.front().end + current_.shift) > at) return;
        tokens = tokens.subspan(1);
        if (!tokens.empty() && std::size_t(tokens.front().end + current_.shift) <= at)
            tokens = {current_.after(at), tokens.end()};
    }
};
enum class LspAction { Completion, Hover, Signature, Definition, References, Rename, Semantic, QuickFix, Format, Inlay };
}
