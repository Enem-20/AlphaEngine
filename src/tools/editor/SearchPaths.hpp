#pragma once

#include "SearchPattern.hpp"

namespace Editor {
class SearchPaths {
    std::optional<SearchPattern> include_, exclude_;

    static auto glob(std::string_view input) -> Alpha::Engine::Result<std::optional<SearchPattern>> {
        std::string pattern;
        while (!input.empty()) {
            auto end = input.find(',');
            auto part = input.substr(0, end);
            input.remove_prefix(end == input.npos ? input.size() : end + 1);
            auto start = part.find_first_not_of(" \t");
            if (start == part.npos) continue;
            part = part.substr(start, part.find_last_not_of(" \t") - start + 1);
            if (part.starts_with("./")) part.remove_prefix(2);
            if (!pattern.empty()) pattern += '|';
            pattern += part.contains('/') ? "(?:^" : "(?:(?:^|/)";
            for (std::size_t i = 0; i < part.size(); ++i) {
                const auto ch = part[i];
                if (ch == '*' && i + 1 < part.size() && part[i + 1] == '*') {
                    ++i;
                    if (i + 1 < part.size() && part[i + 1] == '/') {
                        ++i;
                        pattern += "(?:.*/)?";
                    } else pattern += ".*";
                } else if (ch == '*') pattern += "[^/]*";
                else if (ch == '?') pattern += "[^/]";
                else {
                    if (std::string_view("\\.^$|()[]{}+").contains(ch)) pattern += '\\';
                    pattern += ch;
                }
            }
            pattern += "(?:/.*)?$)";
        }
        if (pattern.empty()) return std::optional<SearchPattern>{};
        auto compiled = SearchPattern::compile(pattern, {.regex = true, .matchCase = false});
        if (!compiled) return Alpha::Engine::fail(compiled.error());
        return std::optional<SearchPattern>{std::move(*compiled)};
    }
    static bool matches(const SearchPattern& pattern, std::string_view path) {
        bool match = false;
        auto status = pattern.scan(path, [&](auto, auto) { match = true; return false; });
        return status && match;
    }

  public:
    static auto compile(std::string_view include, std::string_view exclude) -> Alpha::Engine::Result<SearchPaths> {
        auto required = glob(include);
        if (!required) return Alpha::Engine::fail("Include: " + required.error());
        auto omitted = glob(exclude);
        if (!omitted) return Alpha::Engine::fail("Exclude: " + omitted.error());
        SearchPaths filter;
        filter.include_ = std::move(*required);
        filter.exclude_ = std::move(*omitted);
        return filter;
    }
    bool includes(std::string_view path) const {
        return (!include_ || matches(*include_, path)) && (!exclude_ || !matches(*exclude_, path));
    }
};
}
