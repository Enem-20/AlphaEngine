#pragma once
#include <cstdint>
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <memory>
#include <new>
#endif
#if ALPHA_PLAY_MODULE
#include <chrono>
#include <type_traits>
#endif

namespace Alpha::Engine {
// The Play module owns the samples. A synchronous inspector may read the
// current sample, but never receives a borrowed component or the game.
// Standalone targets have no recorder, storage or runtime checks.
class BehaviorTrace {
  public:
    static constexpr unsigned nodeLimit = 256;
    enum class Break { Never, Executed, Nonzero, Zero };
    enum class Output { ReadOnly, Boolean, Integer, Float, Double };
    enum class Command { Pause, Step, Continue, Detach };
    struct Decision {
        Command command{Command::Pause};
        bool replace{};
        double value{};
    };
    static constexpr bool accepts(Output type, double value) noexcept {
        if (!__builtin_isfinite(value)) return false;
        switch (type) {
        case Output::Boolean: return value == 0 || value == 1;
        case Output::Integer: return value >= -2147483648. && value <= 2147483647. && int(value) == value;
        case Output::Float: return value >= -__FLT_MAX__ && value <= __FLT_MAX__;
        case Output::Double: return true;
        default: return false;
        }
    }
    struct Step {
        double value{};
        unsigned node{}, nanoseconds{};
    };
    // Keep the record format visible to SDK tooling, including headless
    // validators which read PlayApi without building a live Play module.
    struct Sample {
        unsigned index{}, serial{};
        std::uint64_t active[(nodeLimit + 63) / 64]{};
        std::uint64_t edited[(nodeLimit + 63) / 64]{};
        double values[nodeLimit]{};
        Step steps[nodeLimit]{};
        unsigned count{}, omitted{};
        int breakNode{-1};
        double breakValue{};
        bool hit(unsigned node) const noexcept {
            return node < nodeLimit && (active[node / 64] & (std::uint64_t(1) << (node % 64)));
        }
        bool replaced(unsigned step) const noexcept {
            return step < count && (edited[step / 64] & (std::uint64_t(1) << (step % 64)));
        }
        void record(unsigned node, double value, unsigned elapsed = 0) noexcept {
            if (node >= nodeLimit) return;
            values[node] = value;
            active[node / 64] |= std::uint64_t(1) << (node % 64);
            if (count < nodeLimit) steps[count++] = {value, node, elapsed};
            else ++omitted;
        }
    };
    // A null sample closes the inspection UI when the actor ends mid-step.
    using Inspector = Decision (*)(std::uint64_t, const Sample*, Output) noexcept;
    class Recorder {
        static constexpr unsigned capacity = 16;
#if ALPHA_PS1 || ALPHA_MEGADRIVE
        Sample samples_[capacity]{};
#else
        // The editor arms a recorder owned by a loadable Play module.
        // Release the history with the same allocator that acquired it.
        using History = std::unique_ptr<Sample[], void (*)(Sample*) noexcept>;
        History samples_{nullptr, nullptr};
#endif
        std::uint64_t key_{};
        unsigned serial_{}, next_{}, size_{};
        int filter_{-1};
        bool enabled_{}, pending_{};
        unsigned node_{};
        Break condition_{};
        Inspector inspect_{};
        bool stepping_{}, waited_{};
      public:
        Recorder() = default;
        Recorder(const Recorder&) = delete;
        Recorder& operator=(const Recorder&) = delete;
        void arm(std::uint64_t graph, int index, Break condition = Break::Never, unsigned node = 0,
                 Inspector inspect = nullptr) noexcept {
            key_ = graph;
            filter_ = index;
            serial_ = next_ = size_ = 0;
            enabled_ = condition == Break::Never || node < nodeLimit;
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
            if (enabled_ && !samples_) {
                samples_ = History{new (std::nothrow) Sample[capacity],
                                   [](Sample* p) noexcept { delete[] p; }};
                enabled_ = bool(samples_);
            }
#endif
            pending_ = stepping_ = waited_ = false;
            inspect_ = enabled_ && condition != Break::Never ? inspect : nullptr;
            condition_ = condition;
            node_ = node;
        }
        void stop() noexcept { enabled_ = false; }
        bool takePause() noexcept {
            const bool result = pending_;
            pending_ = false;
            return result;
        }
        bool live() const noexcept { return inspect_ != nullptr; }
        bool takeWait() noexcept {
            const bool result = waited_;
            waited_ = false;
            return result;
        }
        int filter() const noexcept { return filter_; }
        Break condition() const noexcept { return condition_; }
        unsigned node() const noexcept { return node_; }
        bool observe(Sample& sample, unsigned node, double value, unsigned elapsed, Output output) noexcept {
            if (!enabled_ || node >= nodeLimit) return false;
            sample.record(node, value, elapsed);
            if (!stepping_) {
                if (condition_ == Break::Never || node != node_) return false;
                if (condition_ == Break::Nonzero && value == 0) return false;
                if (condition_ == Break::Zero && value != 0) return false;
            }
            sample.breakNode = int(node);
            sample.breakValue = value;
            const auto decision = inspect_ ? inspect_(key_, &sample, output) : Decision{};
            if (inspect_) waited_ = true;
            if (decision.replace && accepts(output, decision.value)) {
                const auto result = output == Output::Float ? double(float(decision.value)) : decision.value;
                sample.values[node] = sample.breakValue = result;
                if (!sample.omitted) {
                    const auto index = sample.count - 1;
                    sample.steps[index].value = result;
                    sample.edited[index / 64] |= std::uint64_t(1) << (index % 64);
                }
            }
            stepping_ = decision.command == Command::Step;
            pending_ = decision.command == Command::Pause;
            enabled_ = stepping_ || decision.command == Command::Continue;
            return true;
        }
        void mark(Sample& sample, unsigned node, double value, unsigned elapsed) noexcept {
            observe(sample, node, value, elapsed, Output::ReadOnly);
        }
        void finish() noexcept {
            if (!stepping_) return;
            // A step cannot silently jump to the next actor, even when the
            // last instruction was conditional or failed its range check.
            stepping_ = enabled_ = false;
            pending_ = true;
            inspect_(key_, nullptr, Output::ReadOnly);
        }
        bool recording(std::uint64_t graph) const noexcept { return enabled_ && graph == key_; }
        unsigned size(std::uint64_t graph) const noexcept { return key_ == graph ? size_ : 0; }
        const Sample* recent(std::uint64_t graph, unsigned offset) const noexcept {
            if (offset >= size(graph)) return nullptr;
            return &samples_[(next_ + capacity - 1 - offset) % capacity];
        }
        Sample* begin(std::uint64_t graph, unsigned index) noexcept {
            if (!recording(graph) || (filter_ >= 0 && unsigned(filter_) != index)) return nullptr;
            auto& sample = samples_[next_];
            for (auto& word : sample.active) word = 0;
            for (auto& word : sample.edited) word = 0;
            sample.count = sample.omitted = 0;
            sample.breakNode = -1;
            sample.index = index;
            sample.serial = ++serial_;
            next_ = (next_ + 1) % capacity;
            if (size_ < capacity) ++size_;
            return &sample;
        }
    };
#if ALPHA_PLAY_MODULE
    static Recorder& recorder() noexcept {
        static Recorder storage;
        return storage;
    }
    BehaviorTrace(std::uint64_t graph, unsigned index) noexcept : sample_(recorder().begin(graph, index)) {
        if (sample_) previous_ = Clock::now();
    }
    ~BehaviorTrace() {
        if (sample_) recorder().finish();
    }
    void mark(unsigned node, auto value) const noexcept {
        if (sample_) observe(node, double(value), Output::ReadOnly);
    }
    template<class T>
    void inspect(unsigned node, T& value) const noexcept {
        if (!sample_) return;
        constexpr auto output = std::is_same_v<T, bool> ? Output::Boolean :
                                std::is_same_v<T, int> ? Output::Integer :
                                std::is_same_v<T, float> ? Output::Float :
                                std::is_same_v<T, double> ? Output::Double : Output::ReadOnly;
        if (observe(node, double(value), output) && output != Output::ReadOnly)
            value = T(sample_->breakValue);
    }
  private:
    bool observe(unsigned node, double value, Output output) const noexcept {
        const auto now = Clock::now();
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now - previous_).count();
        previous_ = now;
        if (!recorder().observe(*sample_, node, value, ns > UINT32_MAX ? UINT32_MAX : unsigned(ns), output))
            return false;
        // Time spent waiting for a person is not the next node's cost.
        previous_ = Clock::now();
        return true;
    }
    Sample* sample_;
    using Clock = std::chrono::steady_clock;
    mutable Clock::time_point previous_;
#else
    constexpr BehaviorTrace(std::uint64_t, unsigned) noexcept {}
    constexpr void mark(unsigned, auto) const noexcept {}
    constexpr void inspect(unsigned, auto&) const noexcept {}
#endif
};
} // namespace Alpha::Engine
