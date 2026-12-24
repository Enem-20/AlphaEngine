#pragma once

#include <algorithm>
#include <string_view>

namespace Editor {
constexpr unsigned char asciiLower(unsigned char value) noexcept {
    return value >= 'A' && value <= 'Z' ? static_cast<unsigned char>(value + ('a' - 'A')) : value;
}

constexpr bool asciiCaseEqual(std::string_view left, std::string_view right) noexcept {
    return left.size() == right.size() &&
           std::ranges::equal(left, right, {}, asciiLower, asciiLower);
}

constexpr bool asciiCaseContains(std::string_view text, std::string_view query) noexcept {
    if (query.empty()) return true;
    return std::ranges::search(text, query, {}, asciiLower, asciiLower).begin() != text.end();
}
}
