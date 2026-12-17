#pragma once

#include <Alpha/Engine/Runtime.hpp>
#include "modules/Library.hpp"
#include "core/Published.hpp"
#include <atomic>
#include <map>

namespace Alpha::Engine::detail {

struct Plugin;
struct AssetCache;
struct LoaderEntry {
    const AssetLoader* loader;
    std::shared_ptr<Library> library;
    std::shared_ptr<AssetCache> cache;
};

struct ResourceSlot {
    std::shared_ptr<Plugin> provider;
    std::map<std::string, LoaderEntry, std::less<>> decoders;
};

class ResourceRegistry {
    friend struct Reader;
    Published<ResourceSlot> slots_;
    std::atomic_uint64_t version_{}, revision_{};
public:
    const std::string assetRoot;
    const ResourceMemory& memory;
    SceneResources cache;
    ResourceRegistry(std::string root, const ResourceMemory& allocator)
        : assetRoot(std::move(root)), memory(allocator) {}
    std::uint64_t nextVersion() noexcept { return ++version_; }
    std::uint64_t revision() const noexcept { return revision_.load(std::memory_order_acquire); }
    void invalidate() noexcept { revision_.fetch_add(1, std::memory_order_release); }
    void poll(bool enabled, bool policyChanged);
    Result<std::optional<ResourceSlot>> prepare(const Plugin* old, const std::shared_ptr<Plugin>& next);
    void publish(ResourceSlot slot);
};

}
