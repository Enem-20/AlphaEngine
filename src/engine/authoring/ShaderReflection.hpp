#pragma once
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Alpha::Engine::Authoring {
struct ShaderReflection {
    using Kind = Alpha::Engine::MaterialParameter::Kind;
    struct Field {
        std::string name;
        Kind kind;
        unsigned rows;
        std::string type() const {
            static constexpr const char* types[]{"float","int","bool","float2","float3","float4","texture"};
            std::string value = types[std::to_underlying(kind)];
            return rows ? value + "[" + std::to_string(rows) + "]" : value;
        }
        unsigned width() const {
            static constexpr unsigned widths[]{1,1,1,2,3,4,0};
            return widths[std::to_underlying(kind)];
        }
    };
    std::vector<Field> fields;
    static std::string packet(std::string path) {
        if (path.ends_with(".shade") || path.ends_with(".slang")) path.resize(path.size() - 6);
        else if (path.ends_with(".avariant")) path.resize(path.size() - 9);
        if (!path.ends_with(".ashader")) path += ".ashader";
        return path;
    }
    static Result<ShaderReflection> decode(std::string_view data) {
        auto word = [&]() -> unsigned {
            if (data.size() < 4) return ~0u;
            unsigned value = 0;
            for (int i = 0; i < 4; ++i) value |= unsigned(static_cast<unsigned char>(data[i])) << (8 * i);
            data.remove_prefix(4);
            return value;
        };
        if (data.size() < 24 || data.size() > 16 * 1024 * 1024 || word() != 0x41485341)
            return fail("Invalid shader packet");
        auto version = word(), checksum = word();
        if (!version || version > 5) return fail("Unsupported shader version");
        unsigned hash = 2166136261u;
        for (unsigned char c : data) hash = (hash ^ c) * 16777619u;
        if (hash != checksum) return fail("Corrupt shader packet");
        auto count = word(), source = word(), binary = word();
        if (source > data.size() || binary > data.size() - source) return fail("Invalid shader size");
        data = data.substr(0, data.size() - source - binary);
        ShaderReflection result;
        for (unsigned i = 0; i < count; ++i) {
            auto kind = word();
            word();
            auto length = word();
            auto size = version >= 4 ? word() : 1u;
            auto stride = version >= 4 ? word() : 0u;
            auto rows = version >= 4 ? word() : 1u;
            if (kind > 6 || !length || length > 255 || length > data.size() ||
                !size || size > 1048576 || !rows || rows > 4)
                return fail("Invalid shader field");
            result.fields.push_back({std::string(data.substr(0,length)), Kind(kind), stride || rows > 1 ? size * rows : 0});
            data.remove_prefix(length);
        }
        if (!data.empty()) return fail("Unexpected reflection data");
        return result;
    }
};
}
