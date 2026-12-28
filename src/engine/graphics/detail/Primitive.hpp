#pragma once

#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/Material.hpp>
#if !ALPHA_PS1
#include <numbers>
#endif

namespace Alpha::Engine::detail {

inline float fixedSine(float degrees) {
    degrees -= int(degrees / 360.f) * 360;
    if (degrees > 180) degrees -= 360;
    if (degrees < -180) degrees += 360;
    if (degrees > 90) degrees = 180 - degrees;
    if (degrees < -90) degrees = -180 - degrees;
    const float x = degrees * .01745329252f, t = x * x;
    return x * (1 + t * (-1.f/6 + t * (1.f/120 + t * (-1.f/5040 + t * (1.f/362880 - t/39916800)))));
}

namespace primitives {
using Index = std::uint32_t;
struct Direction { float x, y; };

inline Direction direction(float turns) {
#if ALPHA_PS1
    return {fixedSine(360 * turns + 90), fixedSine(360 * turns)};
#else
    const double angle = 2 * std::numbers::pi * turns;
    return {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
#endif
}

inline void strip(auto& mesh, Index start, Index width) {
    for (Index i = start; i + 1 < start + width; ++i) {
        const Index j = i + width;
        mesh.indices.insert(mesh.indices.end(), {i, i + 1, j + 1, i, j + 1, j});
    }
}

inline void faces(auto& mesh, bool cube) {
    mesh.vertices.reserve(cube ? 24 : 4);
    mesh.indices.reserve(cube ? 36 : 6);
    auto face = [&](float nx, float ny, float nz) {
        const auto start = static_cast<Index>(mesh.vertices.size());
        const float offset = cube ? .5f : 0.f;
        for (float v : {0.f, 1.f}) {
            for (float u : {0.f, 1.f}) {
                const float x = u - .5f, y = v - .5f;
                if (ny != 0)
                    mesh.vertices.push_back({x, ny * offset, -ny * y, nx, ny, nz, u, v});
                else
                    mesh.vertices.push_back({nx * offset + nz * x, y, nz * offset - nx * x, nx, ny, nz, u, v});
            }
        }
        strip(mesh, start, 2);
    };
    face(0, 0, 1);
    if (cube) {
        face(0, 0, -1);
        face(1, 0, 0);
        face(-1, 0, 0);
        face(0, 1, 0);
        face(0, -1, 0);
    }
}

inline void disk(auto& mesh, const auto& ring, int sign) {
    const auto center = static_cast<Index>(mesh.vertices.size());
    const float ny = static_cast<float>(sign), nz = sign ? 0.f : 1.f;
    mesh.vertices.push_back({0, .5f * ny, 0, 0, ny, nz, .5f, .5f});
    for (Index i = 0; i < ring.size(); ++i) {
        const float x = ring[i].x * .5f, y = ring[i].y * .5f;
        mesh.vertices.push_back({x, sign ? .5f * ny : y, sign ? -y : 0.f,
                                0, ny, nz, .5f + x, .5f + (sign < 0 ? -y : y)});
        const auto a = center + i + 1;
        const auto b = i + 1 == ring.size() ? center + 1 : a + 1;
        mesh.indices.insert(mesh.indices.end(), {center, sign < 0 ? b : a, sign < 0 ? a : b});
    }
}

inline void surface(auto& mesh, const auto& ring, Index divisions, bool sphere) {
    const auto n = static_cast<Index>(ring.size());
    const Index stride = n + 1;
    const Index rows = sphere ? divisions - 1 : 2;
    for (Index row = 0; row < rows; ++row) {
        const float v = sphere ? float(row + 1) / float(divisions) : float(row);
        const auto lat = sphere ? direction((v - .5f) * .5f) : Direction{1.f, 0.f};
        const float radius = lat.x, ny = lat.y;
        for (Index i = 0; i <= n; ++i) {
            const auto axis = ring[i == n ? 0 : i];
            const float nx = axis.x * radius, nz = -axis.y * radius;
            mesh.vertices.push_back({.5f * nx, sphere ? .5f * ny : v - .5f, .5f * nz,
                                     nx, ny, nz, float(i) / float(n), v});
        }
        if (row) strip(mesh, (row - 1) * stride, stride);
    }
    if (!sphere) {
        disk(mesh, ring, 1);
        disk(mesh, ring, -1);
        return;
    }
    const Index last = (rows - 1) * stride;
    for (Index i = 0; i < n; ++i) {
        const auto south = static_cast<Index>(mesh.vertices.size());
        const float u = (float(i) + .5f) / float(n);
        mesh.vertices.push_back({0, -.5f, 0, 0, -1, 0, u, 0});
        mesh.vertices.push_back({0,  .5f, 0, 0,  1, 0, u, 1});
        mesh.indices.insert(mesh.indices.end(), {south, i + 1, i, south + 1, last + i, last + i + 1});
    }
}

inline void pyramid(auto& mesh) {
    constexpr float d = .4472136f;
    auto side = [&](float x, float z) {
        const auto base = static_cast<Index>(mesh.vertices.size());
        for (const float s : {-1.f, 1.f})
            mesh.vertices.push_back({.5f * (x + z*s), -.5f, .5f * (z - x*s), 2*x*d, d, 2*z*d,
                                     (s+1)*.5f, 1.f});
        mesh.vertices.push_back({0, .5f, 0, 2*x*d, d, 2*z*d, .5f, 0});
        mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2});
    };
    side(0, 1);
    side(1, 0);
    side(0, -1);
    side(-1, 0);
    for (const float z : {-.5f, .5f})
        for (const float x : {-.5f, .5f})
            mesh.vertices.push_back({x, -.5f, z, 0, -1, 0, x+.5f, z+.5f});
    strip(mesh, 12, 2);
}

inline Status generate(auto& mesh, material_storage::View shape, unsigned segments, unsigned budget) {
    if (shape == "pyramid") {
        if (budget < 34) return fail("Primitive exceeds the geometry budget");
        pyramid(mesh);
    } else if (shape == "quad" || shape == "cube") {
        faces(mesh, shape == "cube");
    } else {
        const bool sphere = shape == "sphere";
        if (!sphere && shape != "circle" && shape != "cylinder") return fail("Unknown primitive");
        if (segments < 3) return fail("A round primitive needs at least 3 segments");
        if (segments > budget / 3) return fail("Primitive exceeds the geometry budget");
        const unsigned long long n = segments;
        const auto divisions = 2 * ((segments + 3) / 4);
        const auto vertices = sphere ? (divisions - 1) * (n + 1) + 2 * n :
                              shape == "circle" ? n + 1 : 4 * (n + 1);
        const auto indices = sphere ? 6 * n * (divisions - 1) : shape == "circle" ? 3 * n : 12 * n;
        if (vertices + indices > budget || vertices > mesh.vertices.max_size() || indices > mesh.indices.max_size())
            return fail("Primitive exceeds the geometry budget");
        mesh.vertices.reserve(static_cast<unsigned>(vertices));
        mesh.indices.reserve(static_cast<unsigned>(indices));
        material_storage::List<Direction, GameLimits::vertices, true> ring;
        ring.reserve(segments);
        for (Index i = 0; i < segments; ++i) ring.push_back(direction(float(i) / float(segments)));
        if (!material_storage::valid(ring)) return fail("Primitive direction capacity exceeded");
        if (shape == "circle") disk(mesh, ring, 0);
        else surface(mesh, ring, divisions, sphere);
    }
    if (!material_storage::valid(mesh.vertices) || !material_storage::valid(mesh.indices))
        return fail("Primitive geometry capacity exceeded");
    return {};
}

}

}
