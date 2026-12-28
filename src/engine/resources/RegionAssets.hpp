#pragma once

#include <Alpha/Engine/WorldStream.hpp>

namespace Alpha::Engine {

// One entry per cache key owned exclusively by this set of regions.
// Do not list persistent scene assets or resources shared with another world.
struct RegionAsset {
    const char* path;
    std::span<const unsigned> regions;
    bool usedBy(unsigned id) const {
        for (auto owner : regions) if (owner == id) return true;
        return false;
    }
};

// Decorate activation hooks, without imposing a resource type, file format or
// cache policy on the stream reader. Keys name entries in the scene cache.
template<class RuntimeType, std::size_t Count>
class RegionAssets {
    RuntimeType& runtime_;
    const RegionAsset (&keys_)[Count];
    RegionHooks next_;
    unsigned users_[Count]{};
    unsigned failures_{};

    void release(unsigned id) {
        auto resources = runtime_.resources();
        for (unsigned i = 0; i < Count; ++i) {
            if (!keys_[i].usedBy(id) || --users_[i]) continue;
            if (!resources.releaseCached(keys_[i].path)) ++failures_;
        }
    }
    Status enter(unsigned id, std::span<const unsigned char> bytes) {
        for (unsigned i = 0; i < Count; ++i)
            if (keys_[i].usedBy(id)) ++users_[i];
        if (!next_.enter) return {};
        auto status = next_.enter(next_.context, id, bytes);
        if (!status) release(id);
        return status;
    }
    void leave(unsigned id) {
        if (next_.leave) next_.leave(next_.context, id);
        release(id);
    }

public:
    RegionAssets(RuntimeType& runtime, const RegionAsset (&keys)[Count], RegionHooks hooks = {})
        : runtime_(runtime), keys_(keys), next_(hooks) {}
    RegionAssets(const RegionAssets&) = delete;
    RegionAssets& operator=(const RegionAssets&) = delete;

    [[nodiscard]] unsigned failures() const { return failures_; }
    [[nodiscard]] RegionHooks hooks() & {
        return {this,
            [](void* p, unsigned id, std::span<const unsigned char> bytes) {
                return static_cast<RegionAssets*>(p)->enter(id, bytes);
            },
            [](void* p, unsigned id) { static_cast<RegionAssets*>(p)->leave(id); },
            [](void* p, unsigned id) -> Status {
                auto& next = static_cast<RegionAssets*>(p)->next_;
                return next.retire ? next.retire(next.context, id) : Status{};
            }};
    }
};

}
