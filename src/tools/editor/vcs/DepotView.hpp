#pragma once
#include <algorithm>
#include <optional>
#include <string>
#include <string_view>

namespace Editor::Vcs {
// The depot name is the only part of a classic View completed by the picker.
struct DepotView {
    std::string_view name, suffix;

    explicit DepotView(std::string_view text) {
        // A pasted //name can replace just the selected name in //depot/...
        // Keep manual View validation separate from completion.
        while (text.starts_with('/')) text.remove_prefix(1);
        name = text.substr(0, text.find('/'));
        suffix = text.substr(name.size());
    }
    static std::optional<std::string_view> prefixAt(std::string_view text, std::size_t cursor) {
        const DepotView before(text.substr(0, cursor));
        if (!before.suffix.empty()) return {};
        auto prefix = before.name;
        while (prefix.starts_with(' ')) prefix.remove_prefix(1);
        while (prefix.ends_with(' ')) prefix.remove_suffix(1);
        return prefix;
    }
    static bool validSegment(std::string_view part) {
        if (part.empty() || part.size() > 128 || part == "." || part == ".." || part.starts_with('-') ||
            part.contains("..."))
            return false;
        return std::ranges::all_of(part, [](unsigned char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                   std::string_view("_-.+()&!~$").contains(char(c)) || c >= 0x80;
        });
    }
    std::string complete(std::string_view depot) const {
        std::string result{"//"};
        result += depot;
        result += suffix.size() > 1 ? suffix : "/...";
        return result;
    }
};
} // namespace Editor::Vcs
