#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/FixedMath.hpp>

using namespace Alpha::Engine;

namespace {
constexpr unsigned n = 30, rows = 5;
#if ALPHA_BENCH_TEXTURED
alignas(4) constexpr auto texture = [] {
    std::array<std::uint16_t, 16 * 16> pixels{};
    for (unsigned i = 0; i < pixels.size(); ++i)
        pixels[i] = pixel(((i >> 2) ^ (i >> 6)) & 1 ? 0xbeceda : 0x85a4ba);
    return pixels;
}();
#endif
constexpr auto grid = [] {
    FixedMesh<(n + 1) * (n + 1), n * rows * 6> mesh;
    unsigned k = 0;
    for (unsigned y = 0; y <= n; ++y) {
        for (unsigned x = 0; x <= n; ++x) {
            const unsigned i = y * (n + 1) + x;
            mesh.vertices[i] = {(int(x)-15) * .125f, (int(y)-15) * .125f,
                                FixedMath::sin12(x * 192 + y * 128) / 16384.f};
            if (x == n || y >= rows) continue;
            for (auto v : {i, i+1, i+n+1, i+1, i+n+2, i+n+1}) mesh.indices[k++] = v;
        }
    }
    return mesh;
}();
}

int Alpha::Engine::runGame(Runtime& runtime) {
    auto& meshes = runtime.meshes();
    for (unsigned frame = 0; !runtime.shouldQuit(); ++frame) {
        auto result = runtime.tick(1.f/30, true, [&]() -> Status {
            Transform t{};
            t.rotation.y = FixedMath::toFloat<8>(FixedMath::sin12(frame * 32));
            if (auto s = meshes.begin(320, 240); !s) return s;
#if ALPHA_BENCH_TEXTURED
            runtime.draw().setAtlas({texture.data(), 16, 16, 1});
            meshes.setSurface({}, {.w=15, .h=15}, 0xffffff);
#endif
            constexpr unsigned vertices = (n+1)*(rows+1);
            for (unsigned y = 0; y < n; y += rows) {
                if (auto s = meshes.draw(t, grid.vertices + y*(n+1), vertices, grid.indices, n*rows*6,
                                         0x184580 + y*0x050302); !s) return s;
            }
            if (meshes.acceleratedVertices() != vertices*(n/rows)) return fail("GTE fallback");
            if (auto s = meshes.submit(runtime.draw()); !s) return s;
            if (runtime.draw().frame().count != n*n*2) return fail("Unexpected triangle count");
            return {};
        });
        if (!result) return 1;
    }
    return 0;
}
