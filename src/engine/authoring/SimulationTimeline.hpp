#pragma once

#include "SimulationInfo.hpp"
#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

namespace Alpha::Engine::Authoring {

// Scale elapsed time before the game's fixed-step accumulator. A single
// manual step always uses the game's native interval, including in replay.
class PlayRate {
    unsigned char index_{3};

public:
    static constexpr std::array speeds{.1f, .25f, .5f, 1.f, 2.f};
    static constexpr std::array<std::string_view, speeds.size()> labels{"0.1x", "0.25x", "0.5x", "1x", "2x"};
    constexpr unsigned index() const { return index_; }
    constexpr float value() const { return speeds[index_]; }
    constexpr bool select(unsigned index) {
        if (index >= speeds.size()) return false;
        index_ = static_cast<unsigned char>(index);
        return true;
    }
    constexpr float delta(float elapsed, bool paused, bool step, unsigned hz) const {
        if (paused) return step ? 1.f / (hz ? hz : 60u) : 0.f;
        return std::min(elapsed * value(), .1f);
    }
};

// The session controls game lifetime. The timeline owns just the input tape
// and pending transport commands, never a snapshot of game or editor objects.
class SimulationTimeline {
    enum class Request { None, Record, Replay, Seek, Load };
    SimulationApi::Tape tape_;
    SimulationApi::Recording loaded_;
    Request pending_{};
    unsigned target_{};
    unsigned seed_{1}, requestedSeed_{1};
    bool seeking_{};

public:
    SimulationInfo info(const SimulationApi& api, void* game) const {
        if (!game || !api.inspect) return {};
        auto state = api.inspect(game);
        state.seed = seed_;
        state.seeking = seeking_ || pending_ == Request::Seek;
        state.target = target_;
        return state;
    }
    bool active() const { return tape_ || pending_ != Request::None; }
    Status save(const SimulationApi& api, void* game, const std::filesystem::path& file,
                std::string_view scene) const {
        if (!api.save || !tape_ || pending_ != Request::None || seeking_)
            return fail("Wait for a recording before saving");
        auto ticks = info(api, game).total;
        if (!ticks) return fail("Record at least one tick before saving");
        return api.save(file, scene, tape_.get(), ticks, seed_);
    }
    Status load(const SimulationApi& api, void* game, const std::filesystem::path& file,
                std::string_view scene) {
        if (!api.load || !info(api, game).available) return fail("Replay files are unavailable");
        if (pending_ != Request::None || seeking_) return fail("Wait for the current replay operation");
        auto recording = api.load(file, scene);
        if (!recording) return fail(recording.error());
        if (!recording->tape || !recording->ticks || recording->ticks > info(api, game).capacity)
            return fail("Invalid simulation recording");
        // The live instance may still read its old tape until the frame boundary.
        loaded_ = std::move(*recording);
        pending_ = Request::Load;
        return {};
    }
    Status record(const SimulationInfo& state, unsigned seed = 1) {
        if (!state.available) return fail("Start Play with a simulation-enabled game module");
        requestedSeed_ = seed;
        pending_ = Request::Record;
        return {};
    }
    Status replay(const SimulationInfo& state) {
        if (!state.total) return fail("Record at least one tick before replaying");
        pending_ = Request::Replay;
        return {};
    }
    Status seek(const SimulationInfo& state, unsigned tick) {
        if (!state.total || tick > state.total) return fail("Choose a tick within the recording");
        target_ = tick;
        pending_ = Request::Seek;
        return {};
    }
    void clear(const SimulationApi& api, void* game) {
        if (game && tape_ && api.end) api.end(game);
        tape_.reset();
        loaded_ = {};
        pending_ = Request::None;
        seeking_ = false;
        target_ = 0;
        seed_ = 1;
    }
    // Defer replacement to the frame boundary so no UI borrows the old game.
    // Seeking forward reuses a valid prefix. Backward seeks reconstruct the
    // initial game and fast-forward simulation without presenting each tick.
    Status prepare(const SimulationApi& api, auto& game, Runtime& runtime, bool& paused, bool& step, auto restart) {
        const auto request = std::exchange(pending_, Request::None);
        if (request != Request::None) {
            auto loaded = std::exchange(loaded_, {});
            auto state = info(api, game.get());
            seeking_ = request == Request::Seek;
            if (!seeking_ || !state.replaying || state.mismatch || state.tick > target_) {
                const bool record = request == Request::Record;
                const bool load = request == Request::Load;
                auto next = record ? api.allocate() : load ? std::move(loaded.tape) : tape_;
                if (!next) return fail("Cannot allocate simulation recording");
                const unsigned seed = record ? requestedSeed_ : load ? loaded.seed : seed_;
                if (auto s = restart(seed); !s) return s;
                seed_ = seed;
                tape_ = std::move(next);
                const unsigned ticks = record ? 0u : load ? loaded.ticks : state.total;
                if (auto s = api.begin(game.get(), tape_.get(), ticks); !s) return s;
            }
            paused = seeking_;
            step = false;
        }
        if (seeking_) {
            paused = true;
            step = false;
            auto state = info(api, game.get());
            if (state.tick < target_) {
                auto status = api.advance(game.get(), runtime, std::min(32u, target_ - state.tick));
                auto next = info(api, game.get());
                if (!status && !next.mismatch) return status;
                if (!next.mismatch && next.tick == state.tick) return fail("Replay made no progress");
                state = next;
            }
            seeking_ = !state.mismatch && state.tick < target_;
        }
        return {};
    }
};
}
