#pragma once

#include "ModuleRegistry.hpp"
#include <Alpha/Engine/FrameProfiler.hpp>
#include <array>
#include <vector>

namespace Alpha::Engine::detail {

class FrameScheduler {
    std::array<std::vector<Plugin*>, static_cast<std::size_t>(Phase::Layout) + 1> updates_;
    std::vector<Plugin*> processors_;
    std::vector<std::pair<const ScriptProvider*, void*>> languages_;
public:
    void rebuild(const ModuleRegistry&);
    void dispatch(Object& object, const NativeType& type, Event event, float dt) const {
        for (auto [api, state] : languages_)
            if (api->language == type.script->language) {
                api->dispatch(state, object, type, event, dt);
                return;
            }
    }
    const auto& processors() const noexcept { return processors_; }
    template<class Scheduler>
    Status runPhase(Scheduler& jobs, Phase phase, float dt, RuntimeProfile& profile) {
        const auto& tasks = updates_[static_cast<std::size_t>(phase)];
        if (tasks.empty()) return {};
        auto run = [&](std::size_t i) { tasks[i]->api->update(tasks[i]->state, dt); };
        if (phase != Phase::MainThread && phase != Phase::Layout) {
            if (!profile.profiler_) return jobs.parallelFor(tasks.size(), run);
            auto zone = FrameProfiler::zone(profile, phase == Phase::BeforeUpdate ? "Before update" : "After update",
                                             tasks.size() == 1 ? tasks.front()->api->name : "Parallel modules");
            return jobs.parallelFor(tasks.size(), run);
        }
        for (std::size_t i = 0; i < tasks.size(); ++i) {
            if (profile.profiler_) {
                auto zone = FrameProfiler::zone(profile, phase == Phase::Layout ? "Layout" : "Main thread", tasks[i]->api->name);
                run(i);
            } else run(i);
        }
        return {};
    }
};

}
