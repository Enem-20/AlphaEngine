#pragma once

#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/Material.hpp>

namespace Alpha::Engine {

struct VertexAttributes {
    static constexpr auto type = "Alpha.VertexAttributes.v1";
    struct Channel {
        material_storage::Name name;
        std::uint32_t width{};
        material_storage::List<float, 4 * GameLimits::vertices, true> values;
    };
    material_storage::List<Channel, 4> channels;

    void clear() { channels.clear(); }
    [[nodiscard]] Status append(material_storage::View name, float x) { return add(name, {x}); }
    [[nodiscard]] Status append(material_storage::View name, float x, float y) { return add(name, {x, y}); }
    [[nodiscard]] Status append(material_storage::View name, float x, float y, float z) { return add(name, {x, y, z}); }
    [[nodiscard]] Status append(material_storage::View name, float x, float y, float z, float w) {
        return add(name, {x, y, z, w});
    }
private:
    Status add(material_storage::View name, std::initializer_list<float> values) {
        if (!material_storage::fits(name, material_storage::Name{})) return fail("Invalid vertex attribute name");
        for (float x : values) if (!material_storage::finite(x)) return fail("Non-finite vertex attribute");
        const auto width = static_cast<std::uint32_t>(values.size());
        for (auto& channel : channels) {
            if (!(channel.name == name)) continue;
            if (channel.width != width) return fail("Inconsistent vertex attribute width");
            const auto size = channel.values.size();
            if (!material_storage::resize(channel.values, size + width)) return fail("Vertex attribute capacity exceeded");
            auto* out = channel.values.data() + size;
            for (float x : values) *out++ = x;
            return {};
        }
        Channel channel{material_storage::Name(name), width, values};
        if (!material_storage::valid(channel.values) || !material_storage::append(channels, static_cast<Channel&&>(channel)))
            return fail("Vertex attribute capacity exceeded");
        return {};
    }
};

struct Drawable {
    static constexpr auto type = "Alpha.Drawable.v1";
    material_storage::Text<8> space = "world";
    material_storage::Text<12> shape;
    AssetRef<Model> model;
    std::uint32_t segments = 32;
    float width = 1, height = 1, depth = 1;
    material_storage::List<ModelVertex, GameLimits::vertices, true> vertices;
    material_storage::List<std::uint32_t, 3 * GameLimits::triangles, true> indices;

    bool empty() const noexcept {
        return shape.empty() && model.path.empty() && vertices.empty() && indices.empty() &&
               material_storage::valid(vertices) && material_storage::valid(indices);
    }

    void clear() noexcept {
        shape.clear();
        model.path.clear();
        vertices.clear();
        indices.clear();
    }

    [[nodiscard]] Result<std::uint32_t> addVertex(float x, float y, float z, float u, float v) {
        if (!shape.empty() || !model.path.empty()) return fail("Clear the drawable before adding vertices");
        if (!finiteVertex(x, y, z, u, v)) return fail("Non-finite drawable vertex");
        const auto index = static_cast<std::uint32_t>(vertices.size());
        if (vertices.size() >= ~std::uint32_t{} || !material_storage::append(vertices, {x, y, z, 0, 0, 1, u, v}))
            return fail("Too many drawable vertices");
        return index;
    }

    [[nodiscard]] Status addTriangle(std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size())
            return fail("Drawable vertex index out of range");
        if (a == b || b == c || a == c) return fail("Drawable triangle requires distinct vertices");
        const auto size = indices.size();
        if (size > ~std::uint32_t{} - 3u || !material_storage::resize(indices, size + 3))
            return fail("Too many drawable indices");
        indices[size] = a;
        indices[size + 1] = b;
        indices[size + 2] = c;
        return {};
    }

    [[nodiscard]] Status setVertex(std::uint32_t i, float x, float y, float z, float u, float v) {
        if (i >= vertices.size()) return fail("Drawable vertex index out of range");
        if (!finiteVertex(x, y, z, u, v)) return fail("Non-finite drawable vertex");
        auto& p = vertices[i];
        p = {x, y, z, p.nx, p.ny, p.nz, u, v};
        return {};
    }

    [[nodiscard]] Status setNormal(std::uint32_t i, float x, float y, float z) {
        if (i >= vertices.size()) return fail("Drawable vertex index out of range");
        if (!finiteVertex(x, y, z, 0, 0) || (x == 0 && y == 0 && z == 0))
            return fail("Drawable normal must be finite and nonzero");
#if ALPHA_PS1
        float scale = x < 0 ? -x : x;
        for (auto f : {y, z}) {
            if (f < 0) f = -f;
            if (f > scale) scale = f;
        }
        x /= scale; y /= scale; z /= scale;
        const auto square = x * x + y * y + z * z;
        float length = 1.f;
        for (unsigned j = 0; j < 5; ++j) length = .5f * (length + square / length);
#else
        const double length = std::hypot(double(x), double(y), double(z));
#endif
        auto& p = vertices[i];
        p.nx = static_cast<float>(x / length);
        p.ny = static_cast<float>(y / length);
        p.nz = static_cast<float>(z / length);
        return {};
    }

private:
    static bool finiteVertex(float x, float y, float z, float u, float v) noexcept {
        using material_storage::finite;
        return finite(x) && finite(y) && finite(z) && finite(u) && finite(v);
    }
};

}
