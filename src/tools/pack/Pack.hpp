#pragma once

#include <Alpha/Json/Json.hpp>
#include <Alpha/Json/Utf8.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace pack {
namespace fs = std::filesystem;
using namespace std::literals;
using namespace Alpha::Json;
using Bytes = std::string;
using U32 = std::uint32_t;
using Names = std::vector<std::string>;
using View = std::string_view;

inline std::string utf8(const fs::path& path) {
    const auto s = path.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
inline std::string context;
[[noreturn]] inline void error(View message) {
    std::fprintf(stderr, "AlphaPack: %s: %s\n", context.c_str(), std::string(message).c_str());
    std::exit(1);
}
inline Bytes read(const fs::path& path, std::size_t limit = 0x7fffffff) {
    std::error_code ec;
    auto size = fs::file_size(path, ec);
    if (ec || size > limit) error("Invalid file size: " + utf8(path));
    std::ifstream file(path, std::ios::binary);
    Bytes data(size, '\0');
    if (!file.read(data.data(), size) || file.peek() != EOF) error("Cannot read " + utf8(path));
    return data;
}
inline Value parse(const fs::path& path) {
    auto result = Codec{}.parse(read(path));
    if (!result) error(result.error());
    return std::move(*result);
}
template <class T> const T& as(const Value& value) {
    if (auto* p = value.getIf<T>()) return *p;
    error("Unexpected JSON type");
}
inline const Value& required(const Value& value, const std::string& name) {
    if (auto* p = value.find(name)) return *p;
    error("Missing " + name);
}
inline void fields(const Value& value, std::initializer_list<View> allowed) {
    for (auto& [name, _] : as<Object>(value))
        if (!std::ranges::contains(allowed, name)) error("Unknown property " + name);
}
inline std::string lower(std::string text) {
    for (char& c : text)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
    return text;
}
inline bool imageFile(View path) {
    return path.ends_with(".png") || path.ends_with(".jpg") || path.ends_with(".jpeg") || path.ends_with(".bmp");
}
inline void u16(Bytes& out, U32 n) {
    out += char(n);
    out += char(n >> 8);
}
inline void u32(Bytes& out, U32 n) {
    u16(out, n);
    u16(out, n >> 16);
}
inline U32 word(View data, unsigned i) { return (unsigned char)data[i] | (U32((unsigned char)data[i + 1]) << 8); }
inline U32 dword(View data, unsigned i) { return word(data, i) | (word(data, i + 2) << 16); }
inline U32 crc(View bytes) {
    static constexpr auto table = [] {
        std::array<U32, 256> values{};
        for (U32 i = 0; i < values.size(); ++i) {
            U32 n = i;
            for (int j = 0; j < 8; ++j)
                n = (n >> 1) ^ ((n & 1) ? 0xedb88320u : 0);
            values[i] = n;
        }
        return values;
    }();
    U32 value = ~0u;
    for (unsigned char c : bytes)
        value = (value >> 8) ^ table[(value ^ c) & 255];
    return ~value;
}
inline U32 hash(View text) {
    U32 h = 2166136261u;
    for (unsigned char c : text)
        h = (h ^ c) * 16777619u;
    return h;
}
inline std::string literal(View text) {
    constexpr auto digits = "0123456789abcdef";
    std::string result = "\"";
    for (unsigned char c : text) {
        result += "\\x";
        result += digits[c >> 4];
        result += digits[c & 15];
    }
    return result + '"';
}
struct Entry {
    std::string name;
    fs::path path;
    std::optional<Bytes> data;
    std::uintmax_t size;
    U32 key;

    std::string textureSource() const {
        if (!data) return name;
        auto base = name.substr(0, name.size() - std::string_view(".amaterial").size());
        return imageFile(lower(utf8(path.extension()))) ? base : base + ".material.json";
    }
};
struct Material {
    std::string texture;
    Names components, lines;
};
Bytes model(const fs::path&);
Bytes texture(const fs::path&, bool png, bool ps1);
Material describe(const fs::path&);
std::string bindings(const std::vector<Entry>&);
}
