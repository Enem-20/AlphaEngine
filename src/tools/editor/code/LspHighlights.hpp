#pragma once

#include "CodeLines.hpp"
#include "LspTypes.hpp"
#include <cctype>
#include <vector>

namespace Editor {
class LspHighlights {
    std::vector<SemanticToken> tokens_;
    std::vector<SemanticSlice> slices_, kept_;
    std::size_t bytes_{};
    unsigned sequence_{};

    static bool joined(std::string_view text, std::size_t at) {
        auto word = [](unsigned char c) { return c >= 128 || c == '_' || std::isalnum(c); };
        return at && at < text.size() && word(text[at - 1]) && word(text[at]);
    }
    void keep(std::span<const SemanticToken> tokens, std::ptrdiff_t shift) {
        if (tokens.empty()) return;
        if (!kept_.empty() && kept_.back().shift == shift) {
            auto& previous = kept_.back().tokens;
            if (previous.data() + previous.size() == tokens.data()) {
                previous = {previous.data(), previous.size() + tokens.size()};
                return;
            }
        }
        kept_.push_back({tokens, shift});
    }

  public:
    LspHighlights() = default;
    LspHighlights(const LspHighlights&) = delete;
    LspHighlights& operator=(const LspHighlights&) = delete;
    void clear() {
        slices_.clear();
        kept_.clear();
        tokens_.clear();
    }
    void install(std::vector<SemanticToken> tokens, std::size_t bytes, unsigned sequence) {
        clear();
        tokens_ = std::move(tokens);
        sequence_ = sequence;
        bytes_ = bytes;
        if (!tokens_.empty()) slices_.push_back({tokens_});
    }
    void retain(std::string_view text, const CodeLines::Edit& edit) {
        if (slices_.empty()) return;
        if (edit.first < 0 || edit.sequence != sequence_ + 1 || edit.pos > bytes_ ||
            edit.removed > bytes_ - edit.pos || std::ptrdiff_t(edit.removed) + edit.delta < 0 ||
            std::ptrdiff_t(text.size()) - std::ptrdiff_t(bytes_) != edit.delta) return clear();
        sequence_ = edit.sequence;
        bytes_ = text.size();
        auto from = edit.pos;
        auto to = from + edit.removed;
        if (joined(text, from)) --from;
        if (joined(text, to + edit.delta)) ++to;
        for (auto slice : slices_) {
            const auto shift = slice.shift;
            if (slice.end() <= from) keep(slice.tokens, shift);
            else if (slice.begin() >= to) keep(slice.tokens, shift + edit.delta);
            else {
                auto first = slice.after(from);
                auto last = std::ranges::lower_bound(first, slice.tokens.end(), to, {},
                                                      [shift](auto& t) { return t.begin + shift; });
                keep({slice.tokens.begin(), first}, shift);
                keep({last, slice.tokens.end()}, shift + edit.delta);
            }
        }
        slices_.swap(kept_);
        kept_.clear();
        if (slices_.size() > 128) clear();
    }
    SemanticView view(std::size_t begin, std::size_t end) const { return {slices_, begin, end}; }
};
}
