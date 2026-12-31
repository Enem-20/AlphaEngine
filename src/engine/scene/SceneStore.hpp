#pragma once

#include "ObjectState.hpp"
#include <atomic>
#include <concepts>
#include <vector>

namespace Alpha::Engine::detail {

class ModuleRegistry;
struct Plugin;

template<class T>
concept ObjectScheduler = requires(T& jobs, std::size_t count, Status (*visit)(std::size_t)) {
    { jobs.parallelFor(count, visit) } -> std::same_as<Status>;
    { jobs.parallelFor(count, visit, 1) } -> std::same_as<Status>;
};

class SceneStore {
    std::size_t groupCount_, nextGroup{};
    std::atomic_bool scheduleDirty{true};
    bool hasScripts_{};
    std::atomic_uint64_t membershipRevision_{};
    std::vector<std::size_t> groupOrder, groupOffsets;
    void rebuildSchedule(const ModuleRegistry&);
public:
    using Objects = std::vector<std::unique_ptr<GameObject>>;
    Objects objects;
    std::uint64_t nextId = 1;
    bool orderedObjectIds = true;

    explicit SceneStore(std::size_t groups) : groupCount_(groups) {}
    Result<GameObject*> create(World&, std::string);
    GameObject* find(std::uint64_t) const noexcept;
    Status destroy(std::uint64_t);
    void restore(Objects& pending, std::uint64_t next);
    struct Replacement {
        ObjectState& object;
        Attachment& attachment;
        std::unique_ptr<Instance> instance;
    };
    struct Checkpoint {
        ObjectState& object;
        Transform transform;
        std::vector<ComponentEdit> values;
        bool committed{};
        explicit Checkpoint(ObjectState& state) : object(state), transform(state.transform) {}
        Status capture();
        ~Checkpoint();
    };
    struct Replacements {
        std::vector<std::unique_ptr<Checkpoint>> checkpoints;
        std::vector<Replacement> scripts;
    };
    Result<Replacements> stage(const Host&, const Plugin* current, const Plugin& candidate);
    void attach(Replacements replacements);
    void detach(const Plugin&);
    void invalidateSchedule() noexcept { scheduleDirty.store(true, std::memory_order_release); }
    bool hasScripts(const ModuleRegistry& modules) {
        if (scheduleDirty) rebuildSchedule(modules);
        return hasScripts_;
    }
    void invalidateMembership() noexcept {
        membershipRevision_.fetch_add(1, std::memory_order_relaxed);
    }
    std::uint64_t membershipRevision() const noexcept {
        return membershipRevision_.load(std::memory_order_relaxed);
    }

    template<class F>
    Status parallelObjects(ObjectScheduler auto& jobs, const ModuleRegistry& modules, F&& visit, std::size_t grain = 0) {
        if (scheduleDirty) rebuildSchedule(modules);
        if (groupOffsets.empty()) {
            if (grain) return jobs.parallelFor(objects.size(), visit, grain);
            return jobs.parallelFor(objects.size(), visit);
        }
        return jobs.parallelFor(groupOffsets.size() - 1, [&](std::size_t group) -> Status {
            Status result;
            for (auto i = groupOffsets[group]; i < groupOffsets[group + 1]; ++i)
                if (auto status = visit(groupOrder[i]); !status && result) result = std::move(status);
            return result;
        }, 1);
    }
};

}
