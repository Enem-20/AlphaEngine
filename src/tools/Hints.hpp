#pragma once
#include <algorithm>
#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#include <map>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace Hints {
using namespace std::literals;
namespace fs = std::filesystem;
using String = std::string;
using View = std::string_view;
using List = std::vector<String>;
using Rows = std::vector<List>;
using Names = std::set<String>;
using Aliases = std::map<String, List>;

inline List split(View text, char delimiter) {
    List items;
    for (auto part : text | std::views::split(delimiter)) items.emplace_back(part.begin(), part.end());
    return items;
}

inline String join(const List& items, View delimiter = ", ") {
    String result;
    for (auto& item : items) {
        if (!result.empty()) result += delimiter;
        result += item;
    }
    return result;
}

inline String read(const fs::path& path) {
    Alpha::IO::InputFile input(path, Alpha::IO::binary | Alpha::IO::ate);
    if (!input || input.tellg() <= 0) return {};
    String data(input.tellg(), '\0');
    input.seekg(0);
    if (!input.read(data.data(), data.size())) return {};
    return data;
}

inline bool word(View key) {
    return !key.empty() && (key.front() < '0' || key.front() > '9') &&
        key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_0123456789") == key.npos;
}
inline bool identifier(const String& key) {
    static const Names reserved{"and","break","do","else","elseif","end","false","for","function","goto","if",
        "in","local","nil","not","or","repeat","return","then","true","until","while"};
    return word(key) && !reserved.contains(key);
}
inline String quote(View name) {
    String out = "\"";
    for (char c : name) {
        if (c == '"' || c == '\\') out += '\\';
        if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out += c;
    }
    return out + '"';
}
inline String field(const String& key) { return identifier(key) ? key : "[" + quote(key) + "]"; }

struct Record {
    List header;
    Rows members;
};
using Records = std::vector<Record>;
String instance(const String&, const Rows&, bool bound = false);
String members(const String&, const Rows&, bool, const String&);
String typeName(String name);
String valueName(String name);
String scripts(const Records&, bool);
String luaScripts(const List&, const Names&, Aliases&);
}
