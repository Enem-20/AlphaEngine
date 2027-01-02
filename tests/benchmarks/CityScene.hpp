#pragma once
#include "../Check.hpp"
#include "../../src/modules/renderer/Meshes.hpp"
#include "MeshBatch.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>

// No window or disk I/O. Drive the normal import cache and submission path
// with two closed facades, a street between them, and a district beyond.
namespace city {
using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

struct District {
    static constexpr unsigned count = 32768;
    std::array<MeshData, 5> geometry;
    std::array<Model, 5> models;
    std::array<std::string, 5> names;
    unsigned loads{};
    Host host{};
    Meshes meshes{1};
    Snapshot frame{1};

    District() {
        geometry[0] = MUST(primitive("cube", 0));
        geometry[1] = MUST(primitive("sphere", 32));
        const StaticMeshLod lod(geometry[1].vertices, geometry[1].indices);
        names[0] = "facade.amesh";
        names[1] = "dome.amesh";
        for (unsigned i = 2; i < models.size(); ++i) {
            geometry[i] = lod.simplify<MeshData>(lod.bounds(geometry[1].vertices), i - 1);
            names[i] = lod.path(lod.prefix(), i - 1);
        }
        for (unsigned i = 0; i < models.size(); ++i)
            models[i] = {geometry[i].vertices, geometry[i].indices};
        host.context = this;
        host.assetEpoch = [](void*) noexcept { return std::uint64_t{1}; };
        host.jobs.workerCount = 1;
        host.jobs.dispatch = [](void*, std::size_t n, ParallelTask task, void* arg, std::size_t) noexcept -> Status {
            for (std::size_t i = 0; i < n; ++i) task(arg, i);
            return {};
        };
        host.loadAsset = [](void* context, const char* name, const char* type, AssetView* out, char*, std::size_t) noexcept {
            auto& data = *static_cast<District*>(context);
            ++data.loads;
            for (unsigned i = 0; i < data.models.size(); ++i) {
                if (data.names[i] != name || data.models[i].indices.empty()) continue;
                *out = {type, sizeof(Model), alignof(Model), &data.models[i], i + 1};
                return true;
            }
            return false;
        };
    }

    // Repeatable order independent of standard-library random distributions.
    static float x(unsigned i) { return (int(i % 256) - 128) / 80.f; }
    std::span<const Quad> submit(bool occlusion, bool gpuVisibility = false, unsigned buildings = count,
                                 float cameraX = 0.f) {
        frame.discard();
        const RenderQuality quality{.occlusion=occlusion,.autoLod=true,.batchInstances=true,.lodDistance=10};
        auto& items = frame.shards.front().quads;
        meshes.camera(0, 1, Camera3D{90}, {.position={cameraX,0,0}});
        const MeshRenderer wall{{names[0]}}, building{{names[1]}};
        auto add = [&](const MeshRenderer& source, Transform pose) {
            meshes.add(0, items.size(), source, pose);
            items.push_back(Quad{.id=1+items.size(),.color={1,1,1,1},.blend=MaterialBlend::Opaque});
        };
        for (int side : {-1,1}) add(wall, {.position={side*5.5f,0,-5},.scale={8,14,.4f}});
        unsigned seed = 923u;
        for (unsigned i = 0; i < buildings; ++i) {
            seed = seed * 1664525u + 1013904223u;
            const float depth = 24 + (seed >> 24);
            const float y = (int(i / 256) - 64) / 80.f;
            add(building, {.position={x(i)*depth, y*depth, -depth}});
        }
        MUST(meshes.begin(host, frame, {}, quality, gpuVisibility ? GpuVisibility::On : GpuVisibility::Off));
        MUST(meshes.finish(host, frame, quality, true));
        meshes.filter(frame);
        cullMeshes(frame, 16.f/9);
        return frame.collect();
    }
};

inline void report() {
    constexpr unsigned warmup = 20, frames = 100;
    using Clock = std::chrono::steady_clock;
    std::array<std::array<double, frames>, 2> samples;
    std::array<unsigned, 2> visible{}, triangles{};
    District city;
    for (unsigned i = 0; i < frames + warmup; ++i) {
        for (unsigned order : {0u, 1u}) {
            const auto mode = (order + i) % 2;
            const auto loads = city.loads;
            const auto start = Clock::now();
            const auto items = city.submit(mode);
            const auto end = Clock::now();
            if (i >= warmup) {
                CHECK(city.loads == loads && visible[mode] == items.size());
                samples[mode][i - warmup] = std::chrono::duration<double, std::micro>(end - start).count();
            }
            if (i != warmup - 1) continue;
            visible[mode] = unsigned(items.size());
            std::array<bool, District::count + 3> seen{};
            for (const auto& q : items) {
                CHECK(q.id && q.id < seen.size() && !seen[q.id]);
                seen[q.id] = true;
                triangles[mode] += unsigned((*q.mesh->model)->indices.size() / 3);
            }
            CHECK(seen[1] && seen[2]);
            for (unsigned n = 0; n < District::count; ++n)
                if (!mode || std::abs(District::x(n)) <= .28f) CHECK(seen[n + 3]);
        }
    }
    CHECK(visible[1] < visible[0] && triangles[1] < triangles[0]);
    for (unsigned i : {0u, 1u}) {
        auto& times = samples[i];
        std::ranges::sort(times);
        std::printf("city=%u occlusion=%u visible=%u triangles=%u frames=%u p50_us=%.2f p95_us=%.2f\n",
                    District::count + 2, i, visible[i], triangles[i], frames,
                    (times[49] + times[50]) * .5, times[94]);
    }
}
}
