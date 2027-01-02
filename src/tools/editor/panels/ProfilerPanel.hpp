#pragma once

#include "Surface.hpp"
#include "BuildReport.hpp"
#include "WorldPanel.hpp"
#include "NetworkLaunch.hpp"
#include "ProfileTimeline.hpp"
#include <Alpha/Engine/FrameProfiler.hpp>

namespace Editor {
class ProfileComparison;
class ProfileBuildPanel;
class ProfileLive;
class ProfileGrowth;
class ProfilerPanel {
    using Profiler = Alpha::Engine::FrameProfiler;
    enum class View { CPU, GPU, Allocations, Sizes, Memory, Builds, World, Network, Timeline, Compare, Live };
    static constexpr std::array<std::string_view, 11> labels{"CPU", "GPU", "Alloc", "Sizes", "Memory", "Build", "World", "Network", "Timeline", "Compare", "Live"};
    Profiler profiler_;
    ProfileTimeline timeline_;
    std::unique_ptr<ProfileComparison> comparison_;
    std::unique_ptr<ProfileBuildPanel> buildTimings_;
    std::unique_ptr<ProfileLive> live_;
    void pollLive();
#if ALPHA_PROFILE_ALLOCATIONS
    bool watching_{}, watchFailed_{};
    std::unique_ptr<ProfileGrowth> growth_;
#endif
    std::string notice_;
    bool exportFailed_{};
    Alpha::Engine::Net::Simulation link_{};
    NetworkLaunch launch_;
    NetworkLaunch::Mode mode_{NetworkLaunch::Mode::Project};
    NetworkLaunch::Devices devices_{NetworkLaunch::Devices::KeyboardPad};
    std::string scene_;
    bool unsaved_{};
    unsigned clients_{2};
    bool bots_{};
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
    ProfilerPanel();
    ~ProfilerPanel();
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
    [[nodiscard]] auto frame(Alpha::Engine::Runtime& runtime, std::string_view scene = {}, bool unsaved = false) {
        if (scene_ != scene) scene_.assign(scene);
        unsaved_ = unsaved;
        if (live_) pollLive();
        if (profiler_.recording()) timeline_.sampleJobs(runtime.jobs());
        observe();
        applyLink(runtime);
        return profiler_.frame(runtime);
    }
    void draw(Surface& ui, Box box, Alpha::Engine::Window* window = nullptr);
};
}
