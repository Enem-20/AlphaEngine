#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/GameInput.hpp>
#include <span>

namespace Alpha::Engine::Game {

#if ALPHA_PLAY_MODULE
struct ReplayAudit {
    unsigned layout{}, position{}, rotation{}, scale{};
    static void mix(unsigned& sum, unsigned bits) { sum = (sum ^ bits) * 16777619u; }
    static void vector(unsigned& sum, const auto& v) {
        for (float n : {v.x, v.y, v.z}) mix(sum, n == 0 ? 0u : __builtin_bit_cast(unsigned, n));
    }
    const char* difference(const ReplayAudit& actual) const {
        if (layout != actual.layout) return "Scene, hierarchy or activation changed";
        if (position != actual.position) return "Object position changed";
        if (rotation != actual.rotation) return "Object rotation changed";
        if (scale != actual.scale) return "Object scale changed";
        return "Game audit values changed";
    }
};
#endif

// Override for commands with transient inputs other than GameInput::pressed.
// A sample can span zero, one or several simulation steps.
template<class T>
struct CommandPolicy {
    static void assign(T& out, const T& in) {
        if constexpr (requires { out.players.transfer(in.players, assignPort); }) {
            out.players.transfer(in.players, assignPort);
            if constexpr (requires { out.scene = in.scene; }) out.scene = in.scene;
        } else out = in;
    }
    static void merge(T& out, const T& in) {
        if constexpr (requires { out.mergeInput(in); }) out.mergeInput(in);
        else if constexpr (requires { out.players.transfer(in.players, mergePort); }) {
            out.players.transfer(in.players, mergePort);
            if constexpr (requires { out.scene = in.scene; }) if (in.scene >= 0) out.scene = in.scene;
        } else if constexpr (requires { out.pressed |= in.pressed; }) {
            auto pressed = out.pressed;
            out = in;
            out.pressed |= pressed;
        } else if constexpr (requires { out.dialogue.mergeInput(in.dialogue); out.scene = in.scene; }) {
            auto dialogue = out.dialogue;
            dialogue.mergeInput(in.dialogue);
            const auto scene = in.scene < 0 ? out.scene : in.scene;
            out = in;
            out.dialogue = dialogue;
            out.scene = scene;
        } else if constexpr (requires { out.scene = in.scene; }) {
            auto destination = in.scene < 0 ? out.scene : in.scene;
            out = in;
            out.scene = destination;
        } else out = in;
    }
    static void consume(T& value) {
        if constexpr (requires { value.consumeEdges(); }) value.consumeEdges();
        else {
            if constexpr (requires { value.pressed = 0; }) value.pressed = 0;
            if constexpr (requires { value.scene = -1; }) value.scene = -1;
            if constexpr (requires { value.dialogue.consumeEdges(); }) value.dialogue.consumeEdges();
            if constexpr (requires { value.players.eachCommand(consumePort); }) value.players.eachCommand(consumePort);
        }
    }

private:
    static constexpr auto assignPort = []<class C>(C& out, const C& in) { CommandPolicy<C>::assign(out, in); };
    static constexpr auto mergePort = []<class C>(C& out, const C& in) { CommandPolicy<C>::merge(out, in); };
    static constexpr auto consumePort = []<class C>(C& item) { CommandPolicy<C>::consume(item); };
};

// Storage belongs to the caller. No per-frame scene snapshots or pointers to live inputs.
template<class Commands, unsigned Hz>
class InputReplay {
public:
    struct Entry {
        Commands commands{};
        GameInput input{};
        unsigned state{};
#if ALPHA_PLAY_MODULE
        ReplayAudit audit{};
#endif
    };
    struct Mismatch {
        unsigned tick{}, expected{}, actual{};
#if ALPHA_PLAY_MODULE
        const char* reason{};
#endif
        explicit operator bool() const { return tick != 0; }
    };
    static constexpr unsigned frequency = Hz;

private:
    std::span<Entry> output_;
    std::span<const Entry> input_;
    unsigned cursor_{};
    Mismatch mismatch_{};

public:
    void stop() { output_ = {}; input_ = {}; cursor_ = 0; mismatch_ = {}; }
    [[nodiscard]] Status record(std::span<Entry> storage) {
        if (storage.empty()) return fail("Empty replay storage");
        stop();
        output_ = storage;
        return {};
    }
    [[nodiscard]] Status play(std::span<const Entry> samples, unsigned rate = Hz) {
        if (samples.empty() || rate != Hz) return fail("Invalid replay length or tick rate");
        stop();
        input_ = samples;
        return {};
    }
    bool playing() const { return !input_.empty(); }
    bool recording() const { return !output_.empty(); }
    bool full() const { return recording() && cursor_ == output_.size(); }
    bool finished() const { return playing() && cursor_ == input_.size(); }
    unsigned position() const { return cursor_; }
    unsigned length() const { return playing() ? unsigned(input_.size()) : cursor_; }
    Mismatch mismatch() const { return mismatch_; }
    std::span<const Entry> recorded() const { return output_.first(recording() ? cursor_ : 0u); }

    [[nodiscard]] Status step(const Commands& live, GameInput pad, auto&& run, auto&& fingerprint) {
        if (mismatch_) return fail("Replay state diverged");
        if (finished()) return fail("Replay finished");
        if (recording()) {
            if (cursor_ == output_.size()) return fail("Replay storage full");
            auto& next = output_[cursor_];
            CommandPolicy<Commands>::assign(next.commands, live);
            next.input = pad;
        }
        const Entry* entry = playing() ? &input_[cursor_] : nullptr;
        if (auto status = run(entry ? entry->commands : live, entry ? entry->input : pad); !status) return status;
        if (entry || recording()) {
            const auto digest = fingerprint();
            const unsigned state = [&] {
                if constexpr (requires { digest.value(); }) return digest.value();
                else return digest;
            }();
            if (entry && entry->state != state) {
                mismatch_ = {cursor_ + 1, entry->state, state};
#if ALPHA_PLAY_MODULE
                if constexpr (requires { digest.audit; }) mismatch_.reason = entry->audit.difference(digest.audit);
#endif
                return fail("Replay state diverged");
            }
            if (!entry) {
                output_[cursor_].state = state;
#if ALPHA_PLAY_MODULE
                if constexpr (requires { digest.audit; }) output_[cursor_].audit = digest.audit;
#endif
            }
            ++cursor_;
        }
        return {};
    }
};
}
