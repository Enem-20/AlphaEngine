#pragma once

#include "FrameReference.hpp"
#include "ProjectOptions.hpp"
#include "PlayApi.hpp"
#include "../editor/panels/ProfileExport.hpp"
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/Jobs.hpp>

namespace Alpha::Server {
inline Engine::Status exportRun(Engine::Runtime& runtime, const ProjectOptions& options,
                                std::string_view scene, Editor::ProfileTimeline& timeline,
                                Engine::FrameProfiler& profiler) {
    timeline.sampleJobs(runtime.jobs());
    profiler.record(false);
    return Editor::ProfileExport::save(options.capture, timeline, profiler, options.mode, scene);
}

inline Engine::Status checkProject(Engine::Runtime& runtime, const ProjectOptions& options,
                                   const Editor::PlayApi& api, void* game, const std::string& scene) {
    using namespace Engine;
    const auto& sim = api.simulation;
    unsigned seed = options.seed.value_or(1);
    unsigned ticks = options.ticks;
    float dt = 1.f / 60;
    Authoring::SimulationApi::Tape tape;
    if (!options.replay.empty()) {
        if (!sim.inspect || !sim.begin || !sim.allocate || !sim.load || !sim.save || !sim.end)
            return fail("This module does not support portable replays");
        auto info = sim.inspect(game);
        if (!info.available || !info.hz) return fail("No simulation for this project");
        dt = 1.f / info.hz;
        if (options.recordReplay) {
            if (ticks > info.capacity) return fail("Recording exceeds the simulation capacity");
            tape = sim.allocate();
        } else {
            auto recording = sim.load(options.replay, scene);
            if (!recording) return fail(recording.error());
            if (ticks && ticks != recording->ticks) return fail("Frame count does not match replay length");
            if (options.seed && seed != recording->seed) return fail("Seed does not match replay");
            seed = recording->seed;
            ticks = recording->ticks;
            tape = std::move(recording->tape);
        }
        if (!tape || !ticks || ticks > 36000) return fail("Invalid simulation length");
    }
    // Game systems can consume their first random values during start().
    if (sim.seed) sim.seed(game, seed);
    if (auto s = api.start(game, runtime); !s) return s;
    if (tape) {
        if (auto s = sim.begin(game, tape.get(), options.recordReplay ? 0 : ticks); !s) return s;
    }
    struct Stop {
        const Authoring::SimulationApi& sim;
        void* game;
        ~Stop() { if (game) sim.end(game); }
    } stop{sim, tape ? game : nullptr};

    auto profiler = std::make_unique<FrameProfiler>();
    Editor::ProfileTimeline timeline;
    profiler->record(true);
    FrameReference reference;
    if (!options.reference.empty())
        if (auto s = reference.begin(options.reference, options.recordReference, scene, options.players, ticks); !s) return s;
    api.view(game, {0, 0, 1280, 800});
    for (unsigned i = 1; i <= ticks; ++i) {
        if (runtime.shouldQuit()) return fail("Game stopped before the requested frame count");
        {
            auto frame = profiler->frame(runtime);
            auto status = api.frame(game, runtime, dt);
            if (!status) {
                if (tape) {
                    auto state = sim.inspect(game);
                    if (state.mismatch)
                        return fail("Replay diverged at tick " + std::to_string(state.mismatch) + " (" +
                                    std::string(state.reason) + "), expected " + std::to_string(state.expected) +
                                    ", actual " + std::to_string(state.actual));
                }
                return status;
            }
        }
        timeline.observe(*profiler);
        if (tape) {
            auto info = sim.inspect(game);
            if (info.mismatch) return fail("Replay diverged at tick " + std::to_string(info.mismatch) +
                                           " (" + std::string(info.reason) + ")");
            if (info.tick != i) return fail("Expected one simulation tick at frame " + std::to_string(i));
        }
        // Render verification and serialization must not pollute the CPU samples.
        if (!options.reference.empty()) {
            runtime.draw().begin();
            if (auto s = api.paint(game, runtime); !s) return s;
            if (auto s = reference.inspect(runtime.draw().frame(), i); !s) return s;
            runtime.draw().begin();
        }
    }
    if (options.recordReplay)
        if (auto s = sim.save(options.replay, scene, tape.get(), ticks, seed); !s) return s;
    if (!options.reference.empty())
        if (auto s = reference.finish(options.reference); !s) return s;
    if (!options.capture.empty())
        if (auto s = exportRun(runtime, options, scene, timeline, *profiler); !s) return s;
    const auto& history = profiler->history();
    std::printf("%s  %u frames, %u players  CPU median %.3f ms  p95 %.3f ms  (%u samples)  seed %u\n",
                scene.c_str(), ticks, options.players, history.percentile(50), history.p95(), history.count, seed);
    return {};
}
}
