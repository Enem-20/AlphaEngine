#include "Check.hpp"
#include "../src/modules/renderer/QuadGeometry.hpp"
#include "RenderTypes.hpp"
#include <cmath>

using namespace Alpha::Engine::Render;

int main() {
    for (int i = -360; i <= 360; ++i) {
        const float angle = i * 0.0174532925f;
        const float c = std::cos(angle), s = std::sin(angle);
        const float x = 19.25f, y = -36.f;
        const float w = i % 31, h = i % 23 - 9.5f;
        const auto xy = quadCorners(x, y, w, h, c, s);
        for (int j = 0; j < 4; ++j) {
            const float dx = (j == 0 || j == 3) ? -w : w;
            const float dy = j < 2 ? -h : h;
            CHECK(std::abs(xy[2*j] - (x + c*dx - s*dy)) < 1e-5f);
            CHECK(std::abs(xy[2*j+1] - (y + s*dx + c*dy)) < 1e-5f);
        }
    }
    Snapshot snapshot(3);
    const Quad original{2.f, 42, {10, 0, 20, 0, 20, 10, 10, 10}, {1, 0, 0, 1}};
    WindowView view{};
    std::vector<Quad> scratch;
    CHECK(view.project({&original, 1}, scratch).data() == &original);
    view.camera = {10, -5, 2};
    const auto projected = view.project({&original, 1}, scratch);
    CHECK(projected.size() == 1 && projected[0].id == 42 && projected[0].color == original.color);
    CHECK(projected[0].xy == std::array<float, 8>{0, 10, 20, 10, 20, 30, 0, 30});
    CHECK(original.xy[0] == 10);
    for (unsigned frame = 0; frame < 3; ++frame) {
        snapshot.shards[0].quads = {{-1.f, 42, {}, {}}, {2.f, 8, {}, {}}};
        snapshot.shards[2].quads = {{2.f, 4, {}, {}}};
        auto batch = snapshot.collect();
        CHECK(batch.size() == 3 && batch[0].id == 42 && batch[1].id == 4 && batch[2].id == 8);
        snapshot.shards[1].quads = {{0.f, 1, {}, {}}, {1.f, 2, {}, {}}};
        batch = snapshot.collect();
        CHECK(batch.size() == 2 && batch[0].id == 1 && batch[1].id == 2);
        CHECK(snapshot.collect().empty());
    }
    const auto window = [](const Quad& q) { return q.overlayWindow; };
    const auto sceneOnly = OverlayRange::select(projected, 1, window);
    CHECK(sceneOnly.sceneEnd == 1 && sceneOnly.first == sceneOnly.end);
    snapshot.shards[1].quads.push_back(original);
    for (auto id : {2u, 1u, 2u}) {
        auto overlay = original;
        overlay.pass = UINT32_MAX;
        overlay.overlayWindow = id;
        overlay.id = snapshot.shards[0].quads.size();
        snapshot.shards[0].quads.push_back(overlay);
    }
    const auto frame = view.project(snapshot.collect(), scratch);
    const auto ui = OverlayRange::select(frame, 2, window);
    CHECK(ui.sceneEnd == 1 && ui.first == 2 && ui.end == 4);
    CHECK(frame[0].xy[0] == 0 && frame[1].overlayWindow == 1 && frame[1].xy == original.xy);
    CHECK(frame[ui.first].id == 0 && frame[ui.first + 1].id == 2 && frame[ui.first].xy == original.xy);
    const auto missing = OverlayRange::select(frame, 3, window);
    CHECK(missing.sceneEnd == 1 && missing.first == missing.end);
    Snapshot single(3);
    auto& source = single.shards[2].quads;
    source = {frame[1], original};
    const auto* storage = source.data();
    MUST(single.consume([&](std::span<Quad> items) -> Alpha::Engine::Status {
        CHECK(items.data() == storage && items.size() == 2 && single.sorted.capacity() == 0);
        view.projectInPlace(items);
        CHECK(items[0].xy == frame[0].xy && items[1].xy == frame[1].xy);
        return {};
    }));
    CHECK(source.empty() && source.data() == storage);
    source.push_back(original);
    single.shards[0].quads.push_back(frame[1]);
    CHECK_ERROR(single.consume([&](std::span<Quad> items) -> Alpha::Engine::Status {
        std::vector<Quad> other;
        CHECK(view.project(items, other)[0].xy == frame[0].xy);
        CHECK(items[0].xy == original.xy && items[1].xy == frame[1].xy);
        return Alpha::Engine::fail("Draw failed");
    }));
    CHECK(single.collect().empty());
}
