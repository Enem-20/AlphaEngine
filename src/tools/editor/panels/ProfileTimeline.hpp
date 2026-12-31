#pragma once

#include <Alpha/Engine/FrameProfiler.hpp>
#include <memory>

namespace Editor {
// The runtime owns only two snapshots. Retain the completed ones in the editor,
// in the same chronological order as FrameProfiler::history().
class ProfileTimeline {
    using Profiler = Alpha::Engine::FrameProfiler;
    using Snapshot = Profiler::Snapshot;
    std::unique_ptr<Snapshot[]> samples_;
    std::uint64_t total_{};
    unsigned selected_{};
    unsigned hz_{60};
    bool armed_{};

public:
    std::uint64_t total() const { return total_; }
    unsigned count() const { return unsigned(std::min<std::uint64_t>(total_, Profiler::window)); }
    unsigned selected() const { return selected_; }
    std::uint64_t number(unsigned index) const { return total_ - count() + 1 + index; }
    const Snapshot& operator[](unsigned index) const { return samples_[(number(index) - 1) % Profiler::window]; }
    unsigned hz() const { return hz_; }
    float budget() const { return 1000.f / hz_; }
    bool armed() const { return armed_; }
    void arm(bool enabled) { armed_ = enabled; }
    void cycleBudget() { hz_ = hz_ == 30 ? 60 : hz_ == 60 ? 120 : hz_ == 120 ? 144 : 30; }

    void clear() {
        armed_ = false;
        total_ = selected_ = 0;
    }
    void select(unsigned index) {
        selected_ = count() ? std::min(index, count() - 1) : 0;
        armed_ = false;
    }
    unsigned peak() const {
        unsigned index{};
        for (unsigned i = 1; i < count(); ++i)
            if ((*this)[i].ms > (*this)[index].ms) index = i;
        return index;
    }
    unsigned late() const {
        unsigned n{};
        for (unsigned i = 0; i < count(); ++i) n += (*this)[i].ms > budget();
        return n;
    }

    // Called between captures, even when a different dock tab is active.
    // Comparing the history cursor skips cancelled frames and repeated draws.
    bool observe(Profiler& profiler) {
        const auto& history = profiler.history();
        if (!history.count || history.next == total_ % Profiler::window) return false;
        if (!samples_) samples_ = std::make_unique<Snapshot[]>(Profiler::window);
        const auto& frame = profiler.latest();
        samples_[total_ % Profiler::window] = frame;
        ++total_;
        selected_ = count() - 1;
        if (!armed_ || frame.ms <= budget()) return false;
        armed_ = false;
        profiler.record(false);
        return true;
    }
};
}
