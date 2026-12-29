#pragma once

#include <Alpha/Engine/AssetStream.hpp>

namespace Alpha::Engine {

// A single request can be in flight. A slot owns the sorted prefix of its
// dependency list already acquired, plus the pending key when loading. All
// bookkeeping is bounded by the resident window rather than the map size.
template <unsigned Slots, class Loader> class WorldAssets {
    static_assert(Slots > 0);
    static constexpr unsigned empty = ~0u;
    struct Slot {
        unsigned id{empty}, count{};
        bool loading{}, retain{};
    } slots_[Slots];
    const WorldAssetPlan* plan_{};
    detail::AssetTransfers<Loader> transfers_;
    static constexpr bool demand = requires(Loader& loader) { loader.attach(nullptr, nullptr); };
    static constexpr bool reuse = GameLimits::dynamic;
    struct Empty {};
    [[no_unique_address]] std::conditional_t<demand || reuse, detail::AssetRequests<8>, Empty> details_;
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
        unsigned ram = plan_->ramBudget - transfers_.overhead(), vram = plan_->vramBudget, scratch{};
        // Selection is closest first. Charge shared dependencies only once.
        for (unsigned i = 0; i <= selected.size(); ++i) {
            for (auto key : plan_->region(i == selected.size() ? id : selected[i])) {
                bool shared = false;
                for (unsigned j = 0; j < i && !shared; ++j)
                    shared = owns(plan_->region(selected[j]), key);
                if (shared) continue;
                const auto& asset = plan_->assets[key];
                if (optional(asset)) continue;
                auto bytes = transfers_.scratch(asset);
                if (bytes > scratch) scratch = bytes;
                if (asset.ram() > ram || asset.vram() > vram) return false;
                ram -= asset.ram();
                vram -= asset.vram();
            }
        }
        return scratch <= ram;
    }
    static bool optional(const WorldAsset& file) {
        return demand && file.kind == WorldAssetKind::Detail;
    }
    // A direct replacement (even with just one slot) can hand off its assets
    // without unloading them before the new chunk has finished reading.
    void selected(std::span<const unsigned> incoming) requires(reuse) {
        bool any{}, replacement{};
        for (unsigned id : incoming) {
            if (plan_->region(id).empty()) continue;
            any = true;
            bool present = false;
            for (const auto& slot : slots_) present |= slot.id == id;
            replacement |= !present;
        }
        if (!any) details_.purge(transfers_);
        for (auto& slot : slots_) {
            slot.retain = replacement && slot.id != empty && !slot.loading &&
                          slot.count == plan_->region(slot.id).size();
            for (unsigned id : incoming)
                if (id == slot.id) slot.retain = false;
        }
    }
    bool request(const char* path) requires(demand) {
        const unsigned key = detail::assetKey(plan_->assets, path);
        if (key == empty || !optional(plan_->assets[key])) return true;
        if (!held(key)) return false;
        return details_.request(key, 1, transfers_) == AssetState::Ready;
    }
    void tick(bool busy) requires(demand) {
        // Even a frame consumed by mandatory loads must retire the previous
        // view's requests. A teleport can happen before an upload ever starts.
        if (busy && !details_.busy()) return details_.expire();
        details_.update(transfers_, plan_->assets, plan_->work, busy);
    }

    Result<bool> prepare(unsigned id, bool cancel) {
        if constexpr (demand) {
            // A previous optional transfer must drain before a region starts.
            if (details_.busy()) return cancel;
        }
        Slot* slot{};
        for (auto& s : slots_) {
            if (s.id == id) { slot = &s; break; }
            if (s.id == empty) slot = &s;
        }
        if (!slot) return fail("Missing world asset slot");
        auto& s = *slot;
        s.id = id;
        auto list = plan_->region(id);
        detail::AssetFrame frame(plan_->work);
        auto result = prepareFiles(s, list, frame, cancel);
        transfers_.operations(frame.count);
        return result;
    }
    Result<bool> prepareFiles(Slot& s, std::span<const unsigned> list, detail::AssetFrame& frame, bool cancel) {
        if (s.loading) {
            ++frame.count;
            auto done = transfers_.poll(list[s.count - 1], cancel);
            if (!done || !*done) return done;
            s.loading = false;
        }
        if (cancel) return true;
        while (s.count < list.size()) {
            const auto key = list[s.count];
            const auto& file = plan_->assets[key];
            if (optional(file) || held(key)) { ++s.count; continue; }
            if constexpr (reuse)
                if (details_.reclaim(transfers_, key)) { ++s.count; continue; }
            if (!frame.available()) return false;
            if constexpr (demand || reuse)
                if (!details_.makeRoom(transfers_, file, frame, [list](unsigned k) { return owns(list, k); }))
                    return false;
            ++frame.count;
            auto started = transfers_.begin(key);
            if (!started) return fail(started.error());
            ++s.count;
            s.loading = true;
            return false;
        }
        return true;
    }
    void release(unsigned id) {
        for (auto& s : slots_) {
            if (s.id != id) continue;
            if (s.loading) transfers_.finish();
            const auto list = plan_->region(id);
            while (s.count) {
                auto key = list[--s.count];
                if (optional(plan_->assets[key]) || held(key)) continue;
                if constexpr (reuse)
                    if (s.retain) { details_.retire(transfers_, key); continue; }
                transfers_.release(key);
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
    void relocate(auto& runtime) noexcept {
        if constexpr (requires { transfers_.loader().relocate(runtime); })
            if (plan_) transfers_.loader().relocate(runtime);
    }

    Status open(auto& runtime, const WorldAssetPlan& plan, unsigned count) {
        if (plan_ || !count || plan.offsets.empty() || plan.offsets.size() - 1 != count ||
            plan.offsets.front() || plan.offsets.back() != plan.indices.size())
            return fail("Invalid world asset table");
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
        if (auto status = transfers_.open(runtime, plan); !status) return status;
        plan_ = &plan;
        if constexpr (reuse)
            stage_.selected = [](void* p, std::span<const unsigned> ids) {
                static_cast<WorldAssets*>(p)->selected(ids);
            };
        for (unsigned i = 0; i < count; ++i) {
            if (fits(i, {})) continue;
            close();
            return fail("Single region exceeds asset RAM or VRAM budget");
        }
        if constexpr (demand) {
            for (const auto& file : plan.assets) {
                if (!optional(file)) continue;
                auto result = transfers_.loader().attach(this, [](void* p, const char* path) {
                    return static_cast<WorldAssets*>(p)->request(path);
                });
                if (!result) { close(); return result; }
                stage_.tick = [](void* p, bool busy) { static_cast<WorldAssets*>(p)->tick(busy); };
                break;
            }
        }
        return {};
    }
    void close() {
        if (!plan_) return;
        if constexpr (demand) {
            if (stage_.tick) {
                transfers_.loader().detach();
                stage_.tick = nullptr;
            }
        }
        if constexpr (demand || reuse) details_.close(transfers_);
        for (auto& slot : slots_) if (slot.id != empty) {
            slot.retain = false;
            release(slot.id);
        }
        transfers_.close();
        plan_ = nullptr;
    }
    const RegionPreparation* stage() const { return plan_ ? &stage_ : nullptr; }
    WorldAssetUsage usage() const {
        auto report = transfers_.usage();
        if constexpr (demand || reuse) details_.report(report);
        return report;
    }
    // Per-region cost includes shared keys. The session total deduplicates them.
    WorldAssetUsage regionUsage(unsigned id) const {
        WorldAssetUsage row{};
        if (plan_ && id != empty) for (const auto& s : slots_) if (s.id == id) {
            for (auto key : plan_->region(id).first(s.count)) {
                if constexpr (demand)
                    if (optional(plan_->assets[key])) {
                        auto status = details_.status(key);
                        if (status != AssetState::Ready && status != AssetState::Loading) continue;
                        if (status == AssetState::Loading) row.ram += transfers_.staging();
                    }
                row.ram += plan_->assets[key].ram();
                row.vram += plan_->assets[key].vram();
            }
            if (s.loading) row.ram += transfers_.staging();
            break;
        }
        return row;
    }
};
} // namespace Alpha::Engine
