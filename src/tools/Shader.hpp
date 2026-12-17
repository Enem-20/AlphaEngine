#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <expected>
#include <fstream>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Shader {
using namespace std::literals;
using Word = std::uint32_t;
using Text = std::string_view;
using Bytes = std::string;
using Status = std::expected<void, std::string>;
using Slots = std::map<std::string, Word, std::less<>>;
constexpr Word base = 80, pushBytes = 128 - base;
constexpr std::array kinds{"float"sv, "int"sv, "bool"sv, "vec2"sv, "vec3"sv, "vec4"sv, "sampler2D"sv};
constexpr Word sampler = 6;
constexpr Word widths[]{1, 1, 1, 2, 3, 4, 0};
constexpr Word alignments[]{1, 1, 1, 2, 4, 4, 1};

struct Field {
    std::string name;
    Word kind, index, count = 1, stride = 0, rows = 1;
};
using Fields = std::vector<Field>;

inline bool identifier(Text name) {
    return !name.empty() && name.size() <= 255 && !(name.front() >= '0' && name.front() <= '9') &&
        name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") == name.npos;
}
inline Word aligned(Word index, Word alignment) { return (index + alignment - 1) & -alignment; }
inline void put(Bytes& out, Word value) {
    if constexpr (std::endian::native == std::endian::big) value = std::byteswap(value);
    out.append(reinterpret_cast<const char*>(&value), 4);
}
inline void blob(Bytes& out, Text data) {
    put(out, data.size());
    out += data;
}

Bytes read(const std::string& path);
Status write(const std::string& path, Text data);
Status packet(const Fields&, Text, Text, Word);
Status shade(const std::string& file, bool prepare);
Status slang(const std::string& stage, bool prepare);

struct Spirv {
    using Pair = std::pair<Word, Word>;
    std::map<Word, std::string> names;
    std::map<Pair, std::string> members;
    std::map<Pair, Word> offsets;
    std::map<Word, Pair> variables;
    std::map<Word, Word> sets, bindings;
    Status inspect(Bytes& code, const Slots& images = {}, bool compute = false, bool push = false);
};
}
