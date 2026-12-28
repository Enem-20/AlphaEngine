#pragma once

#include "Surface.hpp"
#include <Alpha/Engine/FrameProfiler.hpp>

namespace Editor {
class ProfilerPanel {
    using Profiler = Alpha::Engine::FrameProfiler;
    enum class View { CPU, GPU, Allocations, Sizes };
    Profiler profiler_;
    View view_{};
    bool hottest_{};
    int offset_{};
    static std::uint64_t peakResidentBytes();
    void chart(Surface& ui, Box box, const Profiler::History& history) const;
    void systems(Surface& ui, Box box);

public:
    std::string_view view() const {
        return view_ == View::CPU ? "CPU" : view_ == View::GPU ? "GPU" : view_ == View::Sizes ? "Sizes" : "Alloc";
    }
    bool hottest() const { return hottest_; }
    void restore(std::string_view view, bool hottest) {
        view_ = view == "GPU" ? View::GPU : view == "Alloc" ? View::Allocations : view == "Sizes" ? View::Sizes : View::CPU;
        hottest_ = hottest;
        offset_ = 0;
    }
    bool recording() const { return profiler_.recording(); }
    [[nodiscard]] auto frame(Alpha::Engine::Runtime& runtime) {
        return profiler_.frame(runtime, profiler_.recording() ? peakResidentBytes() : 0);
    }
    void draw(Surface& ui, Box box);
};
}
