#pragma once

#include "Palette.hpp"
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

namespace Editor {

class CodeBlocks {
    struct Span {
        unsigned begin, end;
        bool comment;
        Span(std::size_t start, std::size_t stop, bool isComment)
            : begin(unsigned(start)), end(unsigned(stop)), comment(isComment) {}
    };
    std::vector<Span> spans_;
    std::size_t first_{}, scanned_{}, cursor_{};
    unsigned revision_{};

    static bool separator(std::string_view source, std::size_t at) {
        if (!at || at + 1 == source.size()) return false;
        auto hex = [](unsigned char c) { return std::isxdigit(c) != 0; };
        if (!hex(source[at - 1]) || !hex(source[at + 1])) return false;
        auto first = at;
        while (first && (std::isalnum(static_cast<unsigned char>(source[first - 1])) ||
                         source[first - 1] == '_')) --first;
        return std::isdigit(static_cast<unsigned char>(source[first])) ||
               (first && source[first - 1] == '\'');
    }
    void scan(std::string_view source, bool lua, std::size_t until, bool json) {
        auto& i = scanned_;
        while (i < until && i < source.size()) {
            const auto c = source[i];
            if (c != '"' && (json || (c != '\'' && (lua ? c != '[' && c != '-' : c != '/' && c != 'R')))) {
                ++i;
                continue;
            }
            const auto start = i;
            auto tail = source.substr(i);
            const bool comment = !json && tail.starts_with(lua ? "--" : "//");
            if (lua && comment) tail.remove_prefix(2);
            std::string terminator;
            std::size_t length{};
            if (lua && tail.starts_with('[')) {
                const auto end = tail.find_first_not_of('=', 1);
                if (end < tail.size() && tail[end] == '[') {
                    terminator = "]" + std::string(end - 1, '=') + "]";
                    length = end + 1 + (comment ? 2 : 0);
                }
            } else if (!json && !lua && tail.starts_with("/*")) {
                terminator = "*/";
                length = 2;
            } else if (!json && !lua && tail.starts_with("R\"")) {
                const auto end = tail.substr(2, 17).find('(');
                if (end != tail.npos && tail.substr(2, end).find_first_of(" \t\v\f\r\n)\\") == tail.npos) {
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
                if (json && quote != '"') continue;
                if (!lua && quote == '\'' && separator(source, start)) continue;
                while (i < source.size() && source[i] != '\n') {
                    if (source[i++] == quote) break;
                    if (source[i - 1] == '\\' && i < source.size() && (!json || source[i] != '\n')) ++i;
                }
                if (json) {
                    // A minified document can be one line. Scan through its prefix
                    // for quote state without keeping a span for every earlier key.
                    if (i <= first_) continue;
                    constexpr std::size_t limit = 4096;
                    if (spans_.size() == limit) {
                        spans_.erase(spans_.begin(), spans_.begin() + limit / 2);
                        cursor_ = spans_.size();
                        first_ = spans_.front().begin;
                    }
                }
                spans_.push_back({start, i, false});
            }
        }
    }

    void seekJson(std::string_view source, std::size_t at) {
        // JSON strings cannot cross physical lines, even when the last byte is a backslash.
        // Keep the nearby lines on small scrolls and drop the prefix on a jump.
        constexpr std::size_t window = 4096;
        if (at >= first_ && at <= scanned_ + window) return;
        scanned_ = at ? source.rfind('\n', at - 1) + 1 : 0;
        first_ = at > window ? std::max(scanned_, at - window) : scanned_;
        spans_.clear();
    }

public:
    void invalidate(std::string_view source, std::size_t at, unsigned revision, bool lua) {
        revision_ = revision;
        if (!scanned_) return;
        auto from = at ? source.rfind('\n', at - 1) + 1 : 0;
        // C++ raw string openers are at most 19 bytes. Lua long brackets can be arbitrary.
        if (!lua && at > 20) from = std::max(from, at - 20);
        while (!spans_.empty() && spans_.back().end >= from) {
            from = std::min<std::size_t>(from, spans_.back().begin);
            spans_.pop_back();
        }
        scanned_ = std::min(scanned_, from);
        if (scanned_ < first_) first_ = scanned_ = 0;
    }
    std::string cppContext(std::string_view source, std::size_t before, unsigned revision) {
        constexpr std::size_t window = 32768;
        auto start = before > window ? before - window : 0;
        auto probe = start;
        color(source, false, revision, probe, before);
        std::string code(source.substr(start, before - start));
        for (auto it = std::ranges::upper_bound(spans_, start, {}, &Span::end);
             it != spans_.end() && it->begin < before; ++it) {
            auto from = std::max<std::size_t>(start, it->begin) - start;
            auto to = std::min<std::size_t>(before, it->end) - start;
            std::fill(code.begin() + from, code.begin() + to, ' ');
        }
        return code;
    }
    unsigned color(std::string_view text, bool lua, unsigned revision, std::size_t& i, std::size_t stop, bool json = false) {
        if (revision_ != revision) {
            first_ = scanned_ = 0;
            revision_ = revision;
            spans_.clear();
        }
        if (json) seekJson(text, i);
        const auto until = json ? std::min(stop, i + 1) : stop;
        if (scanned_ < until) scan(text, lua, until, json);
        if (spans_.empty() || i >= spans_.back().end) return 0;
        if (cursor_ < spans_.size() && i >= spans_[cursor_].end) ++cursor_;
        if (cursor_ >= spans_.size() || i >= spans_[cursor_].end || (cursor_ && i < spans_[cursor_ - 1].end))
            cursor_ = std::ranges::upper_bound(spans_, i, {}, &Span::end) - spans_.begin();
        const auto& span = spans_[cursor_];
        if (i < span.begin) return 0;
        i = std::min<std::size_t>(stop, span.end);
        if (json) {
            auto after = text.find_first_not_of(" \t\r\n", span.end);
            if (after != text.npos && text[after] == ':') return Palette::codeProperty;
        }
        return span.comment ? Palette::codeComment : Palette::codeString;
    }
};
}
