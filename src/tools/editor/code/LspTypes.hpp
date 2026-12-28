#pragma once

#include <algorithm>
#include <compare>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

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
};
struct CodeSuggestion {
    std::string text, detail;
    std::optional<LspRange> range;
};
enum class LspAction { Completion, Hover, Signature, Definition, References, Rename };
}
