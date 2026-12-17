#pragma once

#include "ModuleRegistry.hpp"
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
    Status runPhase(Scheduler& jobs, Phase phase, float dt) {
        const auto& tasks = updates_[static_cast<std::size_t>(phase)];
        if (tasks.empty()) return {};
        auto run = [&](std::size_t i) { tasks[i]->api->update(tasks[i]->state, dt); };
        if (phase != Phase::MainThread && phase != Phase::Layout)
            return jobs.parallelFor(tasks.size(), run);
        for (std::size_t i = 0; i < tasks.size(); ++i) run(i);
        return {};
    }
};

}
