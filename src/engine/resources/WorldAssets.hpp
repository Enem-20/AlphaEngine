#pragma once

#include <Alpha/Engine/WorldStream.hpp>
#include <cstring>

namespace Alpha::Engine {

enum class WorldAssetKind : unsigned { Model, Texture };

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

struct WorldAssetPlan {
    std::span<const WorldAsset> assets;
    std::span<const unsigned> indices, offsets;
    unsigned ramBudget{}, vramBudget{};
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
};

// A single request can be in flight. A slot owns the sorted prefix of its
// dependency list already acquired, plus the pending key when loading. All
// bookkeeping is bounded by the resident window rather than the map size.
template <unsigned Slots, class Loader> class WorldAssets {
    static_assert(Slots > 0);
    static constexpr unsigned empty = ~0u;
    struct Slot {
        unsigned id{empty}, count{};
        bool loading{};
    } slots_[Slots];
    const WorldAssetPlan* plan_{};
    Loader loader_;
    WorldAssetUsage usage_{};
    unsigned overhead_{}, staging_{};
    RegionPreparation stage_{
        this,
        [](void* p, unsigned id, std::span<const unsigned> selected) {
            return static_cast<WorldAssets*>(p)->fits(id, selected);
        },
        [](void* p, unsigned id, bool cancel) { return static_cast<WorldAssets*>(p)->prepare(id, cancel); },
        [](void* p, unsigned id) { static_cast<WorldAssets*>(p)->release(id); }};

    static bool owns(std::span<const unsigned> keys, unsigned key) {
        unsigned low = 0, end = unsigned(keys.size());
        while (low < end) {
            const unsigned middle = low + (end - low) / 2;
            if (keys[middle] < key)
                low = middle + 1;
            else
                end = middle;
        }
        return low < keys.size() && keys[low] == key;
    }
    bool held(unsigned key) const {
        for (const auto& s : slots_)
            if (s.id != empty && owns(plan_->region(s.id).first(s.count), key)) return true;
        return false;
    }
    bool fits(unsigned id, std::span<const unsigned> selected) const {
        unsigned ram = plan_->ramBudget - overhead_, vram = plan_->vramBudget, scratch{};
        // Selection is closest first. Charge shared dependencies only once.
        for (unsigned i = 0; i <= selected.size(); ++i) {
            for (auto key : plan_->region(i == selected.size() ? id : selected[i])) {
                bool shared = false;
                for (unsigned j = 0; j < i && !shared; ++j)
                    shared = owns(plan_->region(selected[j]), key);
                if (shared) continue;
                const auto& asset = plan_->assets[key];
                if constexpr (requires { loader_.scratch(asset); }) {
                    auto bytes = loader_.scratch(asset);
                    if (bytes > scratch) scratch = bytes;
                }
                if (asset.ram() > ram || asset.vram() > vram) return false;
                ram -= asset.ram();
                vram -= asset.vram();
            }
        }
        return scratch <= ram;
    }
    Result<bool> prepare(unsigned id, bool cancel) {
        Slot* slot{};
        for (auto& s : slots_) {
            if (s.id == id) {
                slot = &s;
                break;
            }
            if (s.id == empty) slot = &s;
        }
        if (!slot) return fail("Missing world asset slot");
        auto& s = *slot;
        s.id = id;
        auto list = plan_->region(id);
        if (s.loading) {
            auto done = loader_.poll(plan_->assets[list[s.count - 1]], cancel);
            if (!done || !*done) return done;
            usage_.ram -= staging_;
            staging_ = 0;
            s.loading = false;
            if (!cancel) ++usage_.loads;
        }
        if (cancel) return true;
        while (s.count < list.size()) {
            auto key = list[s.count];
            if (held(key)) {
                ++s.count;
                continue;
            }
            const auto& asset = plan_->assets[key];
            unsigned scratch{};
            if constexpr (requires { loader_.scratch(asset); }) scratch = loader_.scratch(asset);
            if (asset.ram() > usage_.ramBudget - usage_.ram || scratch > usage_.ramBudget - usage_.ram - asset.ram() ||
                asset.vram() > usage_.vramBudget - usage_.vram)
                return fail("World asset budget exceeded");
            auto started = loader_.begin(asset);
            if (!started) return fail(started.error());
            ++s.count;
            staging_ = scratch;
            usage_.ram += asset.ram() + scratch;
            usage_.vram += asset.vram();
            if (usage_.ram > usage_.peakRam) usage_.peakRam = usage_.ram;
            if (usage_.vram > usage_.peakVram) usage_.peakVram = usage_.vram;
            s.loading = true;
            return false;
        }
        return true;
    }
    void release(unsigned id) {
        for (auto& s : slots_) {
            if (s.id != id) continue;
            if (s.loading) {
                loader_.finish();
                usage_.ram -= staging_;
                staging_ = 0;
            }
            const auto list = plan_->region(id);
            while (s.count) {
                auto key = list[--s.count];
                if (held(key)) continue;
                const auto& asset = plan_->assets[key];
                if (!loader_.release(asset)) ++usage_.failures;
                usage_.ram -= asset.ram();
                usage_.vram -= asset.vram();
                ++usage_.releases;
            }
            s = {};
            return;
        }
    }

  public:
    WorldAssets() = default;
    WorldAssets(const WorldAssets&) = delete;
    WorldAssets& operator=(const WorldAssets&) = delete;
    ~WorldAssets() { close(); }

    Status open(auto& runtime, const WorldAssetPlan& plan, unsigned count) {
        if (plan_ || !count || !plan.ramBudget || plan.offsets.empty() || plan.offsets.size() - 1 != count ||
            plan.offsets.front() || plan.offsets.back() != plan.indices.size())
            return fail("Invalid world asset table");
        const char* previous{};
        for (const auto& asset : plan.assets) {
            if (!asset.bytes || !detail::validRegion({asset.path, {}, 1, 1}) ||
                (previous && std::strcmp(previous, asset.path) >= 0) ||
                (asset.kind != WorldAssetKind::Model && asset.kind != WorldAssetKind::Texture) ||
                (asset.kind == WorldAssetKind::Texture && asset.bytes % 4))
                return fail("Invalid or unsorted world asset");
            previous = asset.path;
        }
        for (unsigned i = 0; i < count; ++i) {
            if (plan.offsets[i + 1] < plan.offsets[i] || plan.offsets[i + 1] > plan.indices.size())
                return fail("Invalid world asset offsets");
            unsigned last = empty;
            for (auto key : plan.region(i)) {
                if (key >= plan.assets.size() || (last != empty && key <= last))
                    return fail("Invalid world asset index");
                last = key;
            }
        }
        if (auto status = loader_.bind(runtime, plan); !status) return status;
        if constexpr (requires { loader_.scratch(plan.assets.front()); })
            overhead_ = unsigned(plan.assets.size() * sizeof(detail::RegionRecord));
        plan_ = &plan;
        for (unsigned i = 0; i < count; ++i) {
            if (fits(i, {})) continue;
            close();
            return fail("Single region exceeds asset RAM or VRAM budget");
        }
        usage_ = {.ram = overhead_, .peakRam = overhead_, .ramBudget = plan.ramBudget, .vramBudget = plan.vramBudget};
        return {};
    }
    void close() {
        if (!plan_) return;
        for (auto& slot : slots_)
            if (slot.id != empty) release(slot.id);
        loader_.close();
        plan_ = nullptr;
    }
    const RegionPreparation* stage() const { return plan_ ? &stage_ : nullptr; }
    WorldAssetUsage usage() const { return plan_ ? usage_ : WorldAssetUsage{}; }
    // Per-region cost includes shared keys. The session total deduplicates them.
    WorldAssetUsage regionUsage(unsigned id) const {
        WorldAssetUsage row{};
        if (plan_ && id != empty) for (const auto& s : slots_) if (s.id == id) {
            for (auto key : plan_->region(id).first(s.count)) {
                row.ram += plan_->assets[key].ram();
                row.vram += plan_->assets[key].vram();
            }
            if (s.loading) row.ram += staging_;
            break;
        }
        return row;
    }
};

} // namespace Alpha::Engine
