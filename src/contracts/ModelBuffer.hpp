#pragma once
#include <Alpha/Contracts/ModelVertex.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

namespace Alpha::Engine::model_source {
struct Buffer {
    std::vector<ModelVertex> vertices;
    std::vector<std::uint32_t> indices;
    explicit Buffer(std::size_t capacity = 0) : vertices(capacity), indices(capacity) {}
    ModelVertex* points() { return vertices.data(); }
    std::uint32_t* elements() { return indices.data(); }
    std::string encode() const {
        static_assert(std::endian::native == std::endian::little && sizeof(ModelVertex) == 32);
        const std::uint32_t header[]{0x314f4d41, std::uint32_t(vertices.size()), std::uint32_t(indices.size())};
        std::string out(reinterpret_cast<const char*>(header), sizeof(header));
        out.append(reinterpret_cast<const char*>(vertices.data()), vertices.size() * sizeof(ModelVertex));
        out.append(reinterpret_cast<const char*>(indices.data()), indices.size() * sizeof(std::uint32_t));
        return out;
    }
};

struct Layout { std::size_t vertices, indices; };

inline Result<Layout> validate(std::span<const std::byte> data) {
    std::uint32_t h[3];
    if (data.size() < sizeof(h)) return fail("Incomplete model header");
    std::memcpy(h, data.data(), sizeof(h));
    if (h[0] != 0x314f4d41 || !h[1] || !h[2] || h[2] % 3 ||
        data.size() != sizeof(h) + 32ull * h[1] + 4ull * h[2] || data.size() > (128u << 20))
        return fail("Invalid model header");
    auto bytes = data.data() + sizeof(h);
    for (unsigned i = 0; i < h[1] * 8; ++i) {
        float value;
        std::memcpy(&value, bytes + i * 4, 4);
        if (!std::isfinite(value)) return fail("Invalid model vertex");
    }
    bytes += h[1] * 32;
    for (unsigned i = 0; i < h[2]; i += 3) {
        std::uint32_t t[3];
        std::memcpy(t, bytes + i * 4, sizeof(t));
        if (t[0] >= h[1] || t[1] >= h[1] || t[2] >= h[1] || t[0] == t[1] || t[1] == t[2] || t[0] == t[2])
            return fail("Invalid model indices");
    }
    return Layout{h[1], h[2]};
}
}
