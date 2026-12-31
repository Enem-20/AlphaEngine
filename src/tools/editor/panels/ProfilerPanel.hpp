#pragma once

#include "Surface.hpp"
#include "BuildReport.hpp"
#include "WorldPanel.hpp"
#include "NetworkLaunch.hpp"
#include "ProfileTimeline.hpp"
#include <Alpha/Engine/FrameProfiler.hpp>

namespace Editor {
class ProfilerPanel {
    using Profiler = Alpha::Engine::FrameProfiler;
    enum class View { CPU, GPU, Allocations, Sizes, Memory, Builds, World, Network, Timeline };
    static constexpr std::array<std::string_view, 9> labels{"CPU", "GPU", "Alloc", "Sizes", "Memory", "Build", "World", "Network", "Timeline"};
    Profiler profiler_;
    ProfileTimeline timeline_;
    std::string notice_;
    bool exportFailed_{};
    Alpha::Engine::Net::Simulation link_{};
    NetworkLaunch launch_;
    unsigned clients_{2};
    bool bots_{}, projectServer_{};
    void applyLink(Alpha::Engine::Runtime& runtime) const;
    WorldPanel world_;
    View view_{};
    bool hottest_{};
    int offset_{};
    BuildReport targets_;
    void gpu(Surface&, Box);
    void memory(Surface&, Box);
    void network(Surface&, Box);
    void chart(Surface& ui, Box box, const Profiler::History& history) const;
    void systems(Surface& ui, Box box, const Profiler::Snapshot& frame);
    void timeline(Surface& ui, Box box);
    void exportTimeline();
    void observe() {
        if (profiler_.recording() && timeline_.observe(profiler_)) offset_ = 0;
    }

public:
    WorldPanel& world() { return world_; }
    void builds(const BuildReport& report) {
        targets_.clear();
        for (const auto& item : report)
            if (item.memory) targets_.push_back(item);
        if (view_ == View::Builds) offset_ = 0;
    }
    std::string_view view() const {
        return labels[static_cast<unsigned>(view_)];
    }
    bool hottest() const { return hottest_; }
    void restore(std::string_view view, bool hottest) {
        const auto found = std::ranges::find(labels, view);
        view_ = found == labels.end() ? View::CPU : static_cast<View>(found - labels.begin());
        hottest_ = hottest;
        offset_ = 0;
    }
    bool recording() const { return profiler_.recording(); }
    [[nodiscard]] auto frame(Alpha::Engine::Runtime& runtime) {
        observe();
        applyLink(runtime);
        return profiler_.frame(runtime);
    }
    void draw(Surface& ui, Box box);
};
}
