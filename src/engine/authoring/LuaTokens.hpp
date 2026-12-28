#pragma once
#include <string>
#include <string_view>

namespace Alpha::Engine::Authoring::LuaSource {
using namespace std::literals;
constexpr auto letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_"sv;
constexpr auto identifiers = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789"sv;

inline bool lifecycle(std::string_view key) {
    return key == "Awake" || key == "OnEnable" || key == "OnDisable" || key == "OnDestroy" ||
           key == "Update" || key == "Start";
}

struct Tokens {
    std::string_view input;

    bool take(std::string_view token) {
        if (!input.starts_with(token)) return false;
        input.remove_prefix(token.size());
        return true;
    }

    bool skip(std::string* docs = nullptr) {
        for (;;) {
            auto pos = input.find_first_not_of(" \t\r\n");
            input = pos == input.npos ? ""sv : input.substr(pos);
            if (!take("--")) return true;
            if (input.starts_with('[')) {
                const auto end = input.find_first_not_of('=', 1);
                if (end != input.npos && input[end] == '[') {
                    if (!literal()) return false;
                    continue;
                }
            }
            pos = input.find_first_of("\r\n");
            if (docs && input.starts_with("-@")) {
                *docs += input.substr(2, pos == input.npos ? pos : pos - 2);
                *docs += '\n';
            }
            if (pos == input.npos) { input.remove_prefix(input.size()); return true; }
            input.remove_prefix(pos);
        }
    }

    std::string_view word() {
        if (!skip() || input.empty() || !letters.contains(input.front())) return {};
        const auto token = input.substr(0, input.find_first_not_of(identifiers));
        input.remove_prefix(token.size());
        return token;
    }

    bool literal() {
        if (input.front() == '[') {
            const auto end = input.find_first_not_of('=', 1);
            if (end == input.npos || input[end] != '[') {
                input.remove_prefix(1);
                return true;
            }
            const auto close = "]" + std::string(input.substr(1, end - 1)) + "]";
            const auto pos = input.find(close, end + 1);
            if (pos == input.npos) return false;
            input.remove_prefix(pos + close.size());
            return true;
        }
        const char quote = input.front();
        input.remove_prefix(1);
        while (!input.empty()) {
            const char c = input.front();
            input.remove_prefix(1);
            if (c == quote) return true;
            if (c == '\\' && !input.empty()) input.remove_prefix(1);
        }
        return false;
    }
};
}
