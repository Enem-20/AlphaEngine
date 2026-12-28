#pragma once

#include <cstddef>
#include <optional>
#include <string_view>

namespace Editor {
struct IncludeDirective {
    std::string_view path;
    std::size_t begin{}, end{};
    bool angled{};

    static constexpr std::optional<IncludeDirective> parse(std::string_view line) noexcept {
        if (line.ends_with('\n')) line.remove_suffix(1);
        if (line.ends_with('\r')) line.remove_suffix(1);
        if (line.find_first_of("\r\n\0", 0, 3) != line.npos) return {};

        std::size_t pos = line.starts_with("\xef\xbb\xbf") ? 3 : 0;
        const auto skip = [&] {
            while (pos < line.size()) {
                if (std::string_view(" \t\v\f").contains(line[pos])) ++pos;
                else if (line.substr(pos).starts_with("/*")) {
                    const auto close = line.find("*/", pos + 2);
                    pos = close == line.npos ? line.size() : close + 2;
                } else break;
            }
        };
        skip();
        if (pos == line.size() || line[pos++] != '#') return {};
        skip();
        constexpr std::string_view keyword = "include";
        if (!line.substr(pos).starts_with(keyword)) return {};
        pos += keyword.size();
        skip();
        if (pos == line.size() || (line[pos] != '"' && line[pos] != '<')) return {};
        const bool angled = line[pos++] == '<';
        const auto first = pos;
        const auto last = line.find(angled ? '>' : '"', first);
        if (last == line.npos || last == first) return {};
        pos = last + 1;
        skip();
        if (pos != line.size() && !line.substr(pos).starts_with("//")) return {};
        return IncludeDirective{line.substr(first, last - first), first, last, angled};
    }
};
}
