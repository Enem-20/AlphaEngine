#pragma once

#include <Alpha/Engine/InputReplay.hpp>
#include <Alpha/Engine/RenderInterpolation.hpp>
#include <cmath>
#include <type_traits>

namespace Alpha::Engine::Game {

// Remainder in units of ticks keeps a fixed step independent of render cadence.
template<unsigned Hz, unsigned CatchUp = 8>
class FixedClock {
    static_assert(Hz >= 10 && Hz <= 240 && CatchUp > 0);
    float fraction_{};
    unsigned ticks_{}, dropped_{};
public:
    static constexpr float seconds = 1.f / Hz;
    unsigned ticks() const { return ticks_; }
    unsigned dropped() const { return dropped_; }
    float alpha() const { return fraction_; }
    template<class Step, class Running = std::nullptr_t>
    [[nodiscard]] Status advance(float dt, Step&& step, Running running = nullptr) {
        if (!(dt >= 0 && dt < 86400)) return fail("Invalid frame time");
        const float total = fraction_ + dt * Hz;
        unsigned steps = static_cast<unsigned>(total);
        fraction_ = total - float(steps);
        if (fraction_ > .999999f) { ++steps; fraction_ = 0; }
        if (steps > CatchUp) {
            dropped_ += steps - CatchUp;
            steps = CatchUp;
        }
        for (unsigned i = 0; i < steps; ++i) {
            if constexpr (!std::is_same_v<Running, std::nullptr_t>) if (!running()) break;
            if (auto result = step(seconds); !result) return result;
            ++ticks_;
        }
        return {};
    }
};

// Hash logical values only. Handles and padding can change after a reload.
class StateDigest {
    unsigned value_{2166136261u};
    void layout(unsigned bits) {
        add(bits);
#if ALPHA_PLAY_MODULE
        ReplayAudit::mix(audit.layout, bits);
#endif
    }
public:
#if ALPHA_PLAY_MODULE
    ReplayAudit audit;
#endif
    void add(unsigned bits) noexcept { value_ = (value_ ^ bits) * 16777619u; }
    void scalar(float n) noexcept { add(n == 0 ? 0u : __builtin_bit_cast(unsigned, n)); }
    void vector(Vec3 v) noexcept { scalar(v.x); scalar(v.y); scalar(v.z); }
    unsigned value() const noexcept { return value_; }

    void scene(auto& runtime, auto& scenes) {
        if constexpr (requires { scenes.index(); }) layout(scenes.index());
        if constexpr (requires { scenes.objectCount(); scenes.object(runtime, 0); }) {
            const auto count = scenes.objectCount();
            layout(count);
            for (unsigned i = 0; i < count; ++i) {
                auto* object = scenes.object(runtime, i);
                if constexpr (requires { scenes.sourceId(i); }) layout(scenes.sourceId(i));
                if constexpr (requires { scenes.parent(i); }) layout(unsigned(scenes.parent(i)));
                layout(!object ? 0u : (object->active() ? 2u : 1u));
                if (!object) continue;
                const auto& pose = object->transform();
#if ALPHA_PLAY_MODULE
                ReplayAudit::vector(audit.position, pose.position);
                ReplayAudit::vector(audit.rotation, pose.rotation);
                ReplayAudit::vector(audit.scale, pose.scale);
#endif
                vector(pose.position);
                vector(pose.rotation);
                vector(pose.scale);
            }
        }
    }
};

template<class Commands, unsigned Hz, bool Smooth = false, unsigned CatchUp = 8>
class FixedSimulation {
    struct NoHistory {};
    [[no_unique_address]] std::conditional_t<Smooth, RenderInterpolation, NoHistory> history_;
    FixedClock<Hz, CatchUp> clock_;
    Commands pending_{};
    GameInput pad_{};
    bool sampled_{};

public:
    InputReplay<Commands, Hz> replay;
    const auto& clock() const noexcept { return clock_; }
    auto& history() requires Smooth { return history_; }

    void reset() {
        clock_ = {};
        sampled_ = false;
        if constexpr (Smooth) history_.reset();
        replay.stop();
    }
    [[nodiscard]] Status advance(auto& runtime, auto& scenes, float dt, auto&& sample, auto&& update,
                                 auto&& audit) {
        if (!(dt >= 0 && dt < 86400)) return fail("Invalid frame time");
        if (replay.mismatch()) return fail("Replay state diverged");
        if (replay.finished()) return {};
        if (!replay.playing()) {
            decltype(auto) commands = sample();
            if (!sampled_) {
                CommandPolicy<Commands>::assign(pending_, commands);
                pad_ = runtime.input();
            } else {
                CommandPolicy<Commands>::merge(pending_, commands);
                CommandPolicy<GameInput>::merge(pad_, runtime.input());
            }
            sampled_ = true;
        } else sampled_ = false;

        auto fingerprint = [&] {
            StateDigest digest;
            digest.scene(runtime, scenes);
            audit(digest);
            return digest;
        };
        auto tick = [&](const Commands& commands, GameInput pad) -> Status {
            if constexpr (Smooth) {
                if (auto s = history_.capture(runtime, scenes); !s) return s;
            }
            constexpr auto step = FixedClock<Hz, CatchUp>::seconds;
            if (auto s = update(step, commands); !s) return s;
            if (auto s = runtime.advanceScripts(step, pad); !s) return s;
            if constexpr (requires { scenes.sync(runtime); }) scenes.sync(runtime);
            return {};
        };
        return clock_.advance(dt, [&](float) -> Status {
            if (auto s = replay.step(pending_, pad_, tick, fingerprint); !s) return s;
            if (sampled_) {
                CommandPolicy<Commands>::consume(pending_);
                pad_.pressed = 0;
                sampled_ = false;
            }
            return {};
        }, [&] {
#if ALPHA_PLAY_MODULE
            if (replay.full()) return false;
#endif
            return !replay.finished();
        });
    }
    void prepare(auto& runtime, auto& scenes) {
        if constexpr (Smooth) {
            history_.prepare(runtime, scenes, replay.finished() ? 1.f : clock_.alpha());
            runtime.draw().interpolation(&history_);
        }
    }
};

#if ALPHA_SCENE_FIXED_HZ || ALPHA_PLAY_MODULE
#if ALPHA_SCENE_FIXED_HZ
inline constexpr unsigned sceneTickHz = ALPHA_SCENE_FIXED_HZ;
#else
// A variable-step game only uses this clock during a Play recording or replay.
inline constexpr unsigned sceneTickHz = 60;
#endif
template<class Commands>
using SceneSimulation = FixedSimulation<Commands, sceneTickHz,
#if ALPHA_SCENE_INTERPOLATION
                                        true>;
#else
                                        false>;
#endif
#endif
}
