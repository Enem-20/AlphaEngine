#pragma once

#include <charconv>
#include <string>
#include <string_view>

namespace Editor::DebuggerMI {
using Text = std::string_view;

inline std::string quote(Text value) {
    std::string result{"\""};
    for (char ch : value) {
        if (ch == '\\' || ch == '"') result += '\\';
        result += ch;
    }
    return result + '"';
}

inline std::string decode(Text value) {
    if (value.size() < 2 || value.front() != '"' || value.back() != '"') return std::string(value);
    value.remove_prefix(1);
    value.remove_suffix(1);
    std::string result;
    result.reserve(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) {
        char ch = value[i];
        if (ch == '\\' && i + 1 < value.size()) {
            ch = value[++i];
            if (ch == 'n') ch = '\n';
            else if (ch == 't') ch = '\t';
            else if (ch == 'r') ch = '\r';
            else if (ch >= '0' && ch <= '7') {
                int code = ch - '0';
                for (int j = 0; j < 2 && i + 1 < value.size() && value[i + 1] >= '0' && value[i + 1] <= '7'; ++j)
                    code = code * 8 + value[++i] - '0';
                ch = static_cast<char>(code);
            }
        }
        result += ch;
    }
    return result;
}

inline void fields(Text data, auto visit) {
    if (data.size() >= 2 && (data.front() == '{' || data.front() == '[')) {
        data.remove_prefix(1);
        data.remove_suffix(1);
    }
    while (!data.empty()) {
        Text key;
        auto split = data.find_first_of("={[\",");
        if (split != Text::npos && data[split] == '=') {
            key = data.substr(0, split);
            data.remove_prefix(split + 1);
        }
        int depth = 0;
        bool quoted = false;
        std::size_t end = 0;
        for (; end < data.size(); ++end) {
            const auto ch = data[end];
            if (quoted && ch == '\\' && end + 1 < data.size()) ++end;
            else if (ch == '"') quoted = !quoted;
            else if (!quoted) {
                if (ch == '{' || ch == '[') ++depth;
                if (ch == '}' || ch == ']') --depth;
                if (!depth && ch == ',') break;
            }
        }
        if (!visit(key, data.substr(0, end)) || end == data.size()) break;
        data.remove_prefix(end + 1);
    }
}

inline Text find(Text data, Text key) {
    Text result;
    fields(data, [&](Text name, Text value) {
        if (name != key) return true;
        result = value;
        return false;
    });
    return result;
}
inline std::string text(Text data, Text key) { return decode(find(data, key)); }
inline int number(Text data, Text key) {
    auto raw = find(data, key);
    if (raw.size() >= 2 && raw.front() == '"') raw = raw.substr(1, raw.size() - 2);
    if (raw.empty()) return 0;
    int result{};
    auto [p, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), result);
    return ec == std::errc{} && p == raw.data() + raw.size() ? result : 0;
}
}
