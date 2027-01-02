#pragma once

#include "SimulationArchive.hpp"
#include <algorithm>
#include <chrono>
#include <type_traits>
#include <vector>

namespace Alpha::Engine::Authoring {

// Bind a game-specific tape without exposing the input type or any allocator
// operations to the editor executable. Scope keeps live UI panels bound.
template<class Adapter>
SimulationApi simulationBinding() {
    using App = std::remove_reference_t<decltype(Adapter::debugGame(nullptr))>;
    if constexpr (requires(App& app, Runtime& runtime) {
        app.simulation().replay;
        app.advanceSimulation(runtime, 0.f);
    }) {
        using Replay = decltype(std::declval<App&>().simulation().replay);
        using Entries = std::vector<typename Replay::Entry>;
        constexpr unsigned capacity = std::min<unsigned>(60u * Replay::frequency,
                                                         (8u << 20) / sizeof(typename Replay::Entry));
        using Archive = SimulationArchive<Replay, capacity>;
        return {
            [](void* data) {
                const auto& tape = Adapter::debugGame(data).simulation().replay;
                const auto difference = tape.mismatch();
                SimulationInfo state{.available = capacity > 0, .recording = tape.recording(),
                    .replaying = tape.playing(), .hz = Replay::frequency, .tick = tape.position(),
                    .total = tape.length(), .capacity = capacity, .mismatch = difference.tick,
                    .expected = difference.expected, .actual = difference.actual};
                if (difference) {
                    state.tick = difference.tick;
                    state.reason = "Simulation state changed";
                    if constexpr (requires { difference.reason; })
                        if (difference.reason) state.reason = difference.reason;
                }
                return state;
            },
            []() -> SimulationApi::Tape { return std::make_shared<Entries>(unsigned(capacity)); },
            [](void* data, void* buffer, unsigned length) -> Status {
                auto& sim = Adapter::debugGame(data).simulation();
                auto& entries = *static_cast<Entries*>(buffer);
                if (length > entries.size()) return fail("Invalid replay length");
                sim.reset();
                if (!length) return sim.replay.record(entries);
                return sim.replay.play(std::span(entries).first(length));
            },
            [](void* data, Runtime& runtime, unsigned count) -> Status {
                using Clock = std::chrono::steady_clock;
                const auto deadline = Clock::now() + std::chrono::milliseconds(4);
                typename Adapter::PanelScope scope(Adapter::panels(data));
                auto& app = Adapter::debugGame(data);
                for (unsigned i = 0; i < count; ++i) {
                    if (auto s = app.advanceSimulation(runtime, 1.f / Replay::frequency); !s) return s;
                    if (Clock::now() >= deadline) break;
                }
                return {};
            },
            [](void* data) { Adapter::debugGame(data).simulation().reset(); },
            Archive::save, Archive::load,
            [](void* data, unsigned seed) {
                auto& app = Adapter::debugGame(data);
                if constexpr (requires { app.simulationSeed(seed); }) app.simulationSeed(seed);
            }
        };
    } else return {};
}
}
