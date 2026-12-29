#pragma once

#include "core/World.hpp"

namespace Alpha::Engine::detail {

// Keep the native writes of all instances pending until the language runtime
// has accepted the whole edit. One owner can have several copies of a script.
class ScriptReloadBatch {
    struct Owner {
        ObjectState& state;
        Transform before;
    };
    std::vector<Owner> owners_;
    std::vector<ScriptReloadProvider::Target> targets_;

public:
    void collect(ObjectState& owner, const Behaviour& type, std::string_view path) {
        if (!owner.active) return;
        for (const auto& slot : owner.behaviours) {
            auto* instance = slot->instance.get();
            if (!slot->enabled || !instance || instance->api != &type || !instance->active || slot->argument != path)
                continue;
            if (owners_.empty() || &owners_.back().state != &owner) owners_.push_back({owner, owner.transform});
            auto view = owner.view();
            view.native.finish = nullptr;
            targets_.push_back({instance->state, view});
        }
    }

    Result<unsigned> apply(World& world, const Plugin& plugin, const ScriptReloadProvider& provider,
                           const std::string& path, std::string_view source, float dt) {
        RuntimeAccess::Exclusive boundary(world.access, "Script reload in progress");
        for (auto& owner : owners_) owner.state.simulating = true;
        void* edit{};
        auto result = withModuleErrors(world.errors, [&]() -> Status {
            edit = provider.stage(plugin.state, path.c_str(), source, targets_, dt);
            if (!edit) return fail("Script reload rejected: " + path);
            return {};
        });
        if (edit) provider.finish(edit, result.has_value());
        for (auto& [state, before] : owners_) {
            state.simulating = false;
            if (!result) state.transform = before;
            auto view = state.bindings();
            view.finish(view.context, result.has_value());
        }
        if (!result) return fail(std::move(result).error());
        return static_cast<unsigned>(targets_.size());
    }
};

}
