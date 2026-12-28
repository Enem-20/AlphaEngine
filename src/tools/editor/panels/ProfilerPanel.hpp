#pragma once

#include "Surface.hpp"
#include <Alpha/Engine/FrameProfiler.hpp>

namespace Editor {
class ProfilerPanel {
    using Profiler = Alpha::Engine::FrameProfiler;
    enum class View { CPU, GPU, Allocations };
    Profiler profiler_;
    View view_{};
    bool hottest_{};
    int offset_{};
    static std::uint64_t peakResidentBytes();
    void chart(Surface& ui, Box box, const Profiler::History& history) const;
    void systems(Surface& ui, Box box);

public:
    [[nodiscard]] auto frame(Alpha::Engine::Runtime& runtime) {
        return profiler_.frame(runtime, profiler_.recording() ? peakResidentBytes() : 0);
    }
    void draw(Surface& ui, Box box);
};
}
