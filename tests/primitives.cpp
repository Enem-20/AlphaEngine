#include "Check.hpp"
#include "../src/modules/renderer/Primitives.hpp"
#include <cmath>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

namespace {

void check(std::string_view shape, std::uint32_t segments, std::size_t triangles) {
    const auto mesh = MUST(primitive(shape, segments));
    CHECK(mesh.indices.size() == 3 * triangles);
    const bool flat = shape == "quad" || shape == "circle";
    for (const auto& p : mesh.vertices) {
        CHECK(std::abs(p.x) <= .5f && std::abs(p.y) <= .5f && std::abs(p.z) <= .5f);
        CHECK(p.u >= 0 && p.u <= 1 && p.v >= 0 && p.v <= 1);
        CHECK(std::abs(p.nx*p.nx + p.ny*p.ny + p.nz*p.nz - 1) < 1e-5f);
        if (flat) CHECK(p.z == 0 && p.nz == 1 && p.u == p.x + .5f && p.v == p.y + .5f);
        else CHECK(p.nx*p.x + p.ny*p.y + p.nz*p.z > .49999f);
        if (shape == "sphere") CHECK(std::abs(p.x*p.x + p.y*p.y + p.z*p.z - .25f) < 1e-5f);
    }
    std::vector<bool> used(mesh.vertices.size());
    for (const auto index : mesh.indices) {
        CHECK(index < used.size());
        used[index] = true;
    }
    for (bool value : used) CHECK(value);

    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const auto& a = mesh.vertices[mesh.indices[i]];
        const auto& b = mesh.vertices[mesh.indices[i + 1]];
        const auto& c = mesh.vertices[mesh.indices[i + 2]];
        const auto x = (b.y-a.y)*(c.z-a.z) - (b.z-a.z)*(c.y-a.y);
        const auto y = (b.z-a.z)*(c.x-a.x) - (b.x-a.x)*(c.z-a.z);
        const auto z = (b.x-a.x)*(c.y-a.y) - (b.y-a.y)*(c.x-a.x);
        for (const auto& p : {a, b, c}) CHECK(x*p.nx + y*p.ny + z*p.nz > 0);
        CHECK((b.u-a.u)*(c.v-a.v) - (b.v-a.v)*(c.u-a.u) > 0);
    }
    if (shape == "sphere" || shape == "cylinder") {
        const auto& a = mesh.vertices[0];
        const auto& b = mesh.vertices[segments];
        CHECK(a.x == b.x && a.y == b.y && a.z == b.z && a.u == 0 && b.u == 1);
    }
}

}

int main() {
    check("quad", 0, 2);
    check("cube", 0, 12);
    for (unsigned n : {3u, 4u, 7u, 16u, 31u, 64u}) {
        check("circle", n, n);
        check("cylinder", n, 4 * n);
        check("sphere", n, 2 * n * (2 * ((n + 3) / 4) - 1));
    }
    for (const auto* shape : {"circle", "cylinder", "sphere"}) {
        CHECK_ERROR(primitive(shape, 0));
        CHECK_ERROR(primitive(shape, 2));
        CHECK_ERROR(primitive(shape, UINT32_MAX));
    }
    CHECK_ERROR(primitive("sphere", 1000));
    CHECK_ERROR(primitive("cylinder", 100000));
    CHECK_ERROR(primitive("circle", 300000));
    CHECK_ERROR(primitive("unknown", 16));
    CHECK_ERROR(primitive("", 16));
}
