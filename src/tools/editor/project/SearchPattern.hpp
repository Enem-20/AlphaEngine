#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <pcre2.h>
#include <array>
#include <chrono>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>

namespace Editor {
struct SearchOptions {
    bool regex{}, matchCase{true}, wholeWord{};
    bool operator==(const SearchOptions&) const = default;
};

struct SearchSpan {
    std::size_t begin{}, end{};
    bool operator==(const SearchSpan&) const = default;
};

class SearchPattern {
    using Status = Alpha::Engine::Status;
    template<class T> using Result = Alpha::Engine::Result<T>;
    std::string literal_;
    std::unique_ptr<pcre2_code, decltype(&pcre2_code_free)> code_{nullptr, pcre2_code_free};
    bool expand_{};

    static PCRE2_SPTR bytes(std::string_view text) {
        return reinterpret_cast<PCRE2_SPTR>(text.empty() ? "" : text.data());
    }
    static std::string message(int code) {
        PCRE2_UCHAR text[256]{};
        return pcre2_get_error_message(code, text, sizeof text) >= 0
                   ? reinterpret_cast<const char*>(text) : "Regular expression failed";
    }
    static Result<std::string> replacementText(std::string result) {
        if (result.contains('\0')) return Alpha::Engine::fail("Replacement contains a null character");
        std::erase(result, '\r');
        return result;
    }
    static std::string escape(std::string_view text) {
        std::string pattern;
        for (char ch : text) {
            if (std::string_view("\\.^$|()[]{}*+?").contains(ch)) pattern += '\\';
            pattern += ch;
        }
        return pattern;
    }
    struct MatchBudget {
        std::stop_token stop;
        std::chrono::steady_clock::time_point deadline;
        unsigned probes{};
        static int check(pcre2_callout_block*, void* argument) {
            auto& budget = *static_cast<MatchBudget*>(argument);
            if (budget.stop.stop_requested() || (++budget.probes % 1024 == 0 &&
                                                  std::chrono::steady_clock::now() >= budget.deadline))
                return PCRE2_ERROR_CALLOUT;
            return 0;
        }
    };
    Result<std::string> expand(std::string_view subject, std::string_view replacement, PCRE2_SIZE offset,
                               uint32_t options, pcre2_match_data* match) const {
        constexpr auto flags = PCRE2_SUBSTITUTE_MATCHED | PCRE2_SUBSTITUTE_REPLACEMENT_ONLY |
                               PCRE2_SUBSTITUTE_OVERFLOW_LENGTH | PCRE2_SUBSTITUTE_UNSET_EMPTY |
                               PCRE2_SUBSTITUTE_EXTENDED | PCRE2_NO_UTF_CHECK;
        std::array<PCRE2_UCHAR, 256> buffer;
        PCRE2_SIZE size = buffer.size();
        auto apply = [&](PCRE2_UCHAR* output) {
            return pcre2_substitute(code_.get(), bytes(subject), subject.size(), offset, flags | options, match, nullptr,
                                    bytes(replacement), replacement.size(),
                                    output, &size);
        };
        int status = apply(buffer.data());
        if (status >= 0) return replacementText(std::string(reinterpret_cast<const char*>(buffer.data()), size));
        if (status == PCRE2_ERROR_NOMEMORY && size > buffer.size() && size <= maxReplacementBytes) {
            std::string result(size, '\0');
            status = apply(reinterpret_cast<PCRE2_UCHAR*>(result.data()));
            if (status >= 0) {
                result.resize(size);
                return replacementText(std::move(result));
            }
        }
        return Alpha::Engine::fail("Replacement: " + message(status));
    }

  public:
    static constexpr std::size_t maxReplacementBytes = 8 * 1024 * 1024;
    static Result<SearchPattern> compile(std::string_view query, SearchOptions options) {
        if (query.size() > 4096) return Alpha::Engine::fail("Search pattern is too long");
        SearchPattern compiled;
        compiled.expand_ = options.regex;
        if (query.empty() || (!options.regex && options.matchCase && !options.wholeWord)) {
            compiled.literal_ = query;
            return compiled;
        }
        auto pattern = options.regex ? std::string(query) : escape(query);
        if (options.wholeWord) pattern = "(?<!\\w)(?:" + pattern + ")(?!\\w)";
        const uint32_t flags = PCRE2_UTF | PCRE2_UCP | PCRE2_MULTILINE | PCRE2_NEVER_BACKSLASH_C |
                               PCRE2_AUTO_CALLOUT | (options.matchCase ? 0 : PCRE2_CASELESS);
        int error;
        PCRE2_SIZE offset;
        compiled.code_.reset(pcre2_compile(bytes(pattern), pattern.size(), flags, &error, &offset, nullptr));
        if (!compiled.code_) return Alpha::Engine::fail(message(error) + " at byte " + std::to_string(offset + 1));
        return compiled;
    }

    Status scan(std::string_view subject, auto&& match, std::stop_token stop = {},
                std::optional<std::string_view> replacement = {}) const {
        if (!code_) {
            if (literal_.empty()) return {};
            for (auto at = subject.find(literal_); at != subject.npos && !stop.stop_requested();
                 at = subject.find(literal_, at + literal_.size()))
                if (!match(SearchSpan{at, at + literal_.size()}, replacement.value_or(""))) break;
            return {};
        }
        std::unique_ptr<pcre2_match_data, decltype(&pcre2_match_data_free)> data(
            pcre2_match_data_create_from_pattern(code_.get(), nullptr), pcre2_match_data_free);
        std::unique_ptr<pcre2_match_context, decltype(&pcre2_match_context_free)> context(
            pcre2_match_context_create(nullptr), pcre2_match_context_free);
        if (!data || !context) return Alpha::Engine::fail("Cannot allocate search matcher");
        pcre2_set_match_limit(context.get(), 150000);
        pcre2_set_depth_limit(context.get(), 1000);
        pcre2_set_heap_limit(context.get(), 2048);
        MatchBudget budget{stop, std::chrono::steady_clock::now() + std::chrono::milliseconds(200)};
        pcre2_set_callout(context.get(), MatchBudget::check, &budget);
        PCRE2_SIZE offset = 0;
        uint32_t options = 0, validated = 0;
        do {
            if (stop.stop_requested()) break;
            const auto status = pcre2_match(code_.get(), bytes(subject), subject.size(), offset, options | validated,
                                           data.get(), context.get());
            if (status == PCRE2_ERROR_NOMATCH || stop.stop_requested()) break;
            if (status == PCRE2_ERROR_CALLOUT) return Alpha::Engine::fail("Regular expression took too long");
            if (status < 0) return Alpha::Engine::fail(message(status));
            validated = PCRE2_NO_UTF_CHECK;
            const auto* positions = pcre2_get_ovector_pointer(data.get());
            SearchSpan span{positions[0], positions[1]};
            if (!replacement || !expand_) {
                if (!match(span, replacement.value_or(""))) break;
            } else {
                auto text = expand(subject, *replacement, offset, options, data.get());
                if (!text) return Alpha::Engine::fail(text.error());
                if (!match(span, *text)) break;
            }
        } while (pcre2_next_match(data.get(), &offset, &options));
        return {};
    }
};
}
