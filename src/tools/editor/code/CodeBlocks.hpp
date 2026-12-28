#pragma once

#include "Palette.hpp"
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

namespace Editor {

class CodeBlocks {
    struct Span {
        std::size_t begin, end;
        bool comment;
    };
    std::vector<Span> spans_;
    std::size_t scanned_{};
    unsigned revision_{};

    void scan(std::string_view source, bool lua, std::size_t until) {
        auto& i = scanned_;
        while (i < until && i < source.size()) {
            const auto start = i;
            auto tail = source.substr(i);
            const bool comment = tail.starts_with(lua ? "--" : "//");
            if (lua && comment) tail.remove_prefix(2);
            std::string terminator;
            std::size_t length{};
            if (lua && tail.starts_with('[')) {
                const auto end = tail.find_first_not_of('=', 1);
                if (end < tail.size() && tail[end] == '[') {
                    terminator = "]" + std::string(end - 1, '=') + "]";
                    length = end + 1 + (comment ? 2 : 0);
                }
            } else if (!lua && tail.starts_with("/*")) {
                terminator = "*/";
                length = 2;
            } else if (!lua && tail.starts_with("R\"")) {
                const auto end = tail.substr(2, 17).find('(');
                if (end != tail.npos) {
                    terminator = ")" + std::string(tail.substr(2, end)) + "\"";
                    length = end + 3;
                }
            }
            if (length) {
                auto end = source.find(terminator, start + length);
                i = end == source.npos ? source.size() : end + terminator.size();
                spans_.push_back({start, i, comment || terminator == "*/"});
            } else if (comment) {
                i = std::min(source.find('\n', start), source.size());
                spans_.push_back({start, i, true});
            } else {
                const char quote = source[i++];
                if (quote != '"' && quote != '\'') continue;
                while (i < source.size() && source[i] != '\n') {
                    if (source[i++] == quote) break;
                    if (source[i - 1] == '\\' && i < source.size()) ++i;
                }
            }
        }
    }

public:
    void invalidate(std::string_view source, std::size_t at, unsigned revision) {
        revision_ = revision;
        if (!scanned_) return;
        auto from = at ? source.rfind('\n', at - 1) + 1 : 0;
        while (!spans_.empty() && spans_.back().end >= from) {
            from = std::min(from, spans_.back().begin);
            spans_.pop_back();
        }
        scanned_ = std::min(scanned_, from);
    }
    unsigned color(std::string_view text, bool lua, unsigned revision, std::size_t& i, std::size_t stop) {
        if (revision_ != revision) {
            scanned_ = 0;
            revision_ = revision;
            spans_.clear();
        }
        if (scanned_ < stop) scan(text, lua, stop);
        if (spans_.empty() || i >= spans_.back().end) return 0;
        auto it = std::upper_bound(spans_.begin(), spans_.end(), i,
            [](std::size_t pos, const Span& span) { return pos < span.end; });
        if (it == spans_.end() || i < it->begin) return 0;
        i = std::min(stop, it->end);
        return it->comment ? Palette::codeComment : Palette::codeString;
    }
};
}
