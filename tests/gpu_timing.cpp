#include "Check.hpp"
#include "GpuTimeline.hpp"
#include <Alpha/Engine/FrameProfiler.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

namespace {
struct Device {
    RuntimeProfile state;
    Device& device() { return *this; }
    RuntimeProfile* profile() { return &state; }
};
struct Capture {
    Device services_;
    FrameProfiler* profiler_{};
};
}

int main() {
    MeshDraw mesh;
    Quad draw{.mesh = &mesh};
    CHECK(drawPass(draw) == GpuPass::Geometry);
    std::array<float, 8> light{};
    mesh.irradiance = &light;
    CHECK(drawPass(draw) == GpuPass::Lighting);
    ShaderProgram program;
    ShaderDraw shader{&program};
    draw.shader = &shader;
    CHECK(drawPass(draw) == GpuPass::Geometry);
    program.lighting = true;
    CHECK(drawPass(draw) == GpuPass::Lighting);
    draw.overlayWindow = 1;
    CHECK(drawPass(draw) == GpuPass::UI);

    // The lit draws are recorded before the primary buffer. Execute them
    // between geometry draws, crossing a 32-bit counter wrap.
    GpuTimeline timeline;
    const auto lit = timeline.reserve();
    const auto plain = timeline.reserve();
    CHECK(timeline.mark(GpuPass::Shadow) == 3);
    CHECK(timeline.mark(GpuPass::Geometry) == 4);
    timeline.append(GpuPass::Lighting, lit);
    timeline.append(GpuPass::Geometry, plain);
    CHECK(timeline.mark(GpuPass::PostProcess) == 5);
    CHECK(!timeline.mark(GpuPass::PostProcess));
    CHECK(timeline.mark(GpuPass::UI) == 6 && timeline.end() == 7);
    std::uint64_t times[GpuTimeline::queries]{0xfffffff0, 4, 14, 0xfffffff2, 0xfffffff6, 18, 23, 24};
    const auto sample = timeline.sample(times, 32, 0.5);
    CHECK(sample.breakdown && sample.total == 20);
    CHECK(sample.ns == decltype(sample.ns){1, 2, 9, 5, 2, 1});
    times[plain] = 3;
    CHECK(!timeline.sample(times, 32, 0.5).breakdown);

    // Excessive alternation degrades to total-only timing without overrunning
    // the pool or attributing the remaining work to the last recorded pass.
    timeline.reset();
    for (unsigned i = 0; i <= GpuTimeline::limit; ++i)
        timeline.mark(i % 2 ? GpuPass::Geometry : GpuPass::Lighting);
    CHECK(timeline.end() + 1 == GpuTimeline::queries);
    times[0] = 0;
    times[timeline.end()] = 100;
    auto crowded = timeline.sample(times, 64, 1);
    CHECK(!crowded.breakdown && crowded.total == 100);

    Capture runtime;
    auto& gpu = runtime.services_.state.gpu;
    // Without a recording the profiler should retain at most one snapshot
    // and the small counters, never the full set of per-zone histories.
    static_assert(sizeof(FrameProfiler) < 2 * sizeof(FrameProfiler::Snapshot));
    FrameProfiler profiler;
    profiler.clear();
    CHECK(!profiler.recording() && !profiler.latest().count);
    CHECK(!profiler.gpuHistory(GpuPass::UI).count && !profiler.systemHistory(0).count);
    CHECK(!profiler.jobTrace());
    profiler.record(true);
    GpuProfile::Request request;
    {
        auto frame = profiler.frame(runtime);
        request = GpuProfile::request(&gpu);
    }
    CHECK(!profiler.gpuHistory().count && !GpuProfile::request(&gpu));
    request.publish(sample);
    { auto frame = profiler.frame(runtime); }
    CHECK(profiler.gpuHistory().count == 1 && profiler.gpuHistory()[0] == 20 / 1000000.f);
    CHECK(profiler.gpuHistory(GpuPass::Geometry).p95() == 9 / 1000000.f);
    request.publish(crowded);
    { auto frame = profiler.frame(runtime); }
    CHECK(profiler.gpuHistory().count == 2 && !profiler.gpuHistory(GpuPass::Geometry).count);
    profiler.clear();
    request.publish(sample);
    { auto frame = profiler.frame(runtime); }
    CHECK(!profiler.gpuHistory().count && !profiler.gpuHistory(GpuPass::UI).count);

    {
        auto frame = profiler.frame(runtime);
        auto zone = FrameProfiler::zone(runtime, "Test", "Pause");
    }
    const auto* latest = &profiler.latest();
    const auto* history = &profiler.systemHistory(0);
    profiler.record(false);
    { auto frame = profiler.frame(runtime); }
    profiler.record(true);
    CHECK(latest == &profiler.latest() && latest->count == 1);
    CHECK(history == &profiler.systemHistory(0) && history->count == 1);
    {
        auto frame = profiler.frame(runtime);
        auto zone = FrameProfiler::zone(runtime, "Test", "Pause");
    }
    CHECK(history->count == 2);
    auto captureZone = [&](std::string_view phase, std::string_view name) {
        auto frame = profiler.frame(runtime);
        auto zone = FrameProfiler::zone(runtime, phase, name);
    };
    captureZone("Test", "Pa");
    CHECK(history->count == 1);
    captureZone("Test", "Pa");
    CHECK(history->count == 2);
    captureZone("Testing", "Pa");
    CHECK(history->count == 1);
    profiler.clear();
    CHECK(!history->count && !profiler.latest().count);
}
