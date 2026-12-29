#pragma once

#include "SimulationInfo.hpp"
#include <algorithm>
#include <utility>

namespace Alpha::Engine::Authoring {

// The session controls game lifetime. The timeline owns just the input tape
// and pending transport commands, never a snapshot of game or editor objects.
class SimulationTimeline {
    enum class Request { None, Record, Replay, Seek };
    SimulationApi::Tape tape_;
    Request pending_{};
    unsigned target_{};
    bool seeking_{};

public:
    SimulationInfo info(const SimulationApi& api, void* game) const {
        if (!game || !api.inspect) return {};
        auto state = api.inspect(game);
        state.seeking = seeking_ || pending_ == Request::Seek;
        state.target = target_;
        return state;
    }
    bool active() const { return tape_ || pending_ != Request::None; }
    Status record(const SimulationInfo& state) {
        if (!state.available) return fail("Start Play with a simulation-enabled game module");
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
        pending_ = Request::None;
        seeking_ = false;
        target_ = 0;
    }
    // Defer replacement to the frame boundary so no UI borrows the old game.
    // Seeking forward reuses a valid prefix. Backward seeks reconstruct the
    // initial game and fast-forward simulation without presenting each tick.
    Status prepare(const SimulationApi& api, auto& game, Runtime& runtime, bool& paused, bool& step, auto restart) {
        const auto request = std::exchange(pending_, Request::None);
        if (request != Request::None) {
            auto state = info(api, game.get());
            seeking_ = request == Request::Seek;
            if (!seeking_ || !state.replaying || state.mismatch || state.tick > target_) {
                const bool record = request == Request::Record;
                auto next = record ? api.allocate() : tape_;
                if (!next) return fail("Cannot allocate simulation recording");
                if (auto s = restart(); !s) return s;
                tape_ = std::move(next);
                if (auto s = api.begin(game.get(), tape_.get(), record ? 0u : state.total); !s) return s;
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
