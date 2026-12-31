#pragma once

#include <Alpha/Engine/WorldStream.hpp>
#include <cstring>
#include <type_traits>

namespace Alpha::Engine {

enum class WorldAssetKind : unsigned { Model, Texture, Detail };

// Bytes refer to indexed geometry (vertices + uint32 indices) or RGBA8 pixels.
// PS1 retains 16-bit texture pages and submits projected triangles from RAM.
struct WorldAsset {
    const char* path;
    WorldAssetKind kind;
    unsigned bytes;
    unsigned ram() const {
#if ALPHA_PS1
        if (kind == WorldAssetKind::Texture) return bytes / 2;
#endif
        return bytes;
    }
    unsigned vram() const {
#if ALPHA_PS1
        return kind == WorldAssetKind::Texture ? bytes / 2 : 0u;
#else
        return bytes;
#endif
    }
};

// An operation starts or polls one transfer, or evicts one optional entry.
// Mandatory resources retire atomically with their region.
struct AssetWork {
    unsigned operationsPerFrame{2}, microsecondsPerFrame{};
};

// A material descriptor lives in the scene cache. Its base texture and
// sampler parameters can belong to the world stream.
struct WorldMaterialAsset {
    const char* path;
    unsigned texture;
};

struct WorldAssetPlan {
    std::span<const WorldAsset> assets;
    std::span<const unsigned> indices, offsets;
    unsigned ramBudget{}, vramBudget{};
    AssetWork work{};
    std::span<const WorldMaterialAsset> materials{}; // sorted by material path
    static constexpr unsigned budget([[maybe_unused]] unsigned desktop, [[maybe_unused]] unsigned ps1) {
#if ALPHA_PS1
        return ps1;
#else
        return desktop;
#endif
    }
    auto region(unsigned id) const { return indices.subspan(offsets[id], offsets[id + 1] - offsets[id]); }
};

struct WorldAssetUsage {
    unsigned ram{}, vram{}, peakRam{}, peakVram{}, loads{}, releases{}, failures{};
    unsigned ramBudget{}, vramBudget{};
    unsigned cancelled{}, operations{}, waiting{}, details{};
    unsigned cached{}, cacheHits{}, evictions{}, staging{};
};

namespace detail {

struct AssetFrame {
    StepDeadline deadline;
    unsigned limit, count{};
    explicit AssetFrame(AssetWork work) : deadline(work.microsecondsPerFrame), limit(work.operationsPerFrame) {}
    bool available() const { return count < limit && !deadline.expired(count); }
};

inline unsigned assetKey(std::span<const WorldAsset> list, const char* path) {
    if (!path) return ~0u;
    unsigned lo{}, hi = unsigned(list.size());
    while (lo < hi) {
        const auto m = lo + (hi - lo) / 2;
        const int diff = std::strcmp(list[m].path, path);
        if (!diff) return m;
        if (diff < 0) lo = m + 1;
        else hi = m;
    }
    return ~0u;
}

// Both readers publish to the same cache. A companion borrows the primary
// file table and may only be used alongside a mandatory region read.
template<class Loader, class Companion = void>
class AssetTransfers {
    Loader loader_;
    static constexpr bool paired = !std::is_void_v<Companion>;
    struct Second {
        Companion loader;
        unsigned key{~0u};
    };
    struct Empty {};
    [[no_unique_address]] std::conditional_t<paired, Second, Empty> second_;
    unsigned overhead_{};
    std::span<const WorldAsset> list_{};
    WorldAssetUsage usage_{};

public:
    Loader& loader() { return loader_; }
    void relocate(auto& runtime) noexcept {
        if constexpr (requires { loader_.relocate(runtime); }) loader_.relocate(runtime);
        if constexpr (paired && requires { second_.loader.relocate(runtime); }) second_.loader.relocate(runtime);
    }
    WorldAssetUsage usage() const { return usage_; }
    unsigned overhead() const { return overhead_; }
    unsigned staging() const { return usage_.staging; }
    void hit() { ++usage_.cacheHits; }
    void evict(unsigned key) { ++usage_.evictions; release(key); }
    void operations(unsigned n) { usage_.operations = n; }
    unsigned scratch(const WorldAsset& asset) const {
        if constexpr (requires { loader_.scratch(asset); }) return loader_.scratch(asset);
        else return 0;
    }
    bool fits(const WorldAsset& asset) const {
        const auto free = usage_.ramBudget - usage_.ram;
        return asset.ram() <= free && scratch(asset) <= free - asset.ram() &&
               asset.vram() <= usage_.vramBudget - usage_.vram;
    }
    Status open(auto& runtime, const WorldAssetPlan& plan) {
        if (!list_.empty() || plan.assets.empty() || plan.assets.size() > ~0u ||
            !plan.ramBudget || !plan.work.operationsPerFrame) return fail("Invalid asset stream parameters");
        const char* previous{};
        for (const auto& asset : plan.assets) {
            if (!asset.bytes || !validRegion({asset.path, {}, 1, 1}) ||
                (previous && std::strcmp(previous, asset.path) >= 0) ||
                (asset.kind != WorldAssetKind::Model && asset.kind != WorldAssetKind::Detail &&
                 asset.kind != WorldAssetKind::Texture) ||
                (asset.kind == WorldAssetKind::Texture && asset.bytes % 4))
                return fail("Invalid or unsorted world asset");
            previous = asset.path;
        }
        unsigned overhead{};
        if constexpr (requires { loader_.scratch(plan.assets.front()); }) {
            if (plan.assets.size() > plan.ramBudget / sizeof(RegionRecord))
                return fail("World asset index exceeds RAM budget");
            overhead = unsigned(plan.assets.size() * sizeof(RegionRecord));
        }
        if (auto status = loader_.bind(runtime, plan); !status) return status;
        if constexpr (paired) {
            if (auto status = second_.loader.bindShared(runtime, plan, loader_); !status) {
                loader_.close();
                return status;
            }
        }
        overhead_ = overhead;
        list_ = plan.assets;
        usage_ = {.ram=overhead_, .peakRam=overhead_, .ramBudget=plan.ramBudget, .vramBudget=plan.vramBudget};
        return {};
    }
    Status begin(unsigned key, bool second = false) {
        const auto& item = list_[key];
        if (!fits(item)) return fail("World asset budget exceeded");
        auto started = [&] {
            if constexpr (paired) if (second) return second_.loader.begin(item);
            return loader_.begin(item);
        }();
        if (!started) { ++usage_.failures; return started; }
        if constexpr (paired) if (second) second_.key = key;
        const unsigned bytes = scratch(item);
        usage_.staging += bytes;
        usage_.ram += item.ram() + bytes;
        usage_.vram += item.vram();
        if (usage_.ram > usage_.peakRam) usage_.peakRam = usage_.ram;
        if (usage_.vram > usage_.peakVram) usage_.peakVram = usage_.vram;
        return {};
    }
    Result<bool> poll(unsigned key, bool cancel) {
        auto done = [&] {
            if constexpr (paired) if (second_.key == key) return second_.loader.poll(list_[key], cancel);
            return loader_.poll(list_[key], cancel);
        }();
        if (!done) { ++usage_.failures; return done; }
        if (*done) {
            if constexpr (paired) if (second_.key == key) second_.key = ~0u;
            const unsigned bytes = paired ? scratch(list_[key]) : usage_.staging;
            usage_.ram -= bytes;
            usage_.staging -= bytes;
            if (cancel) ++usage_.cancelled;
            else ++usage_.loads;
        }
        return done;
    }
    void finish() {
        if constexpr (paired) if (second_.key != ~0u) {
            second_.loader.finish();
            second_.key = ~0u;
        }
        loader_.finish();
        usage_.ram -= usage_.staging;
        usage_.staging = 0;
    }
    void release(unsigned key) {
        const auto& item = list_[key];
        // A failed unload must not make the occupied memory available again.
        if (!loader_.release(item)) { ++usage_.failures; return; }
        usage_.ram -= item.ram();
        usage_.vram -= item.vram();
        ++usage_.releases;
    }
    void close() {
        if (list_.empty()) return;
        if constexpr (paired) {
            second_.loader.close();
            second_.key = ~0u;
        }
        loader_.close();
        list_ = {};
        overhead_ = 0;
        usage_ = {};
    }
};
} // namespace detail
} // namespace Alpha::Engine
