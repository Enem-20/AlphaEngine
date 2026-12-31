#pragma once

#include <Alpha/Engine/AssetStream.hpp>
#include <Alpha/Engine/MeshLod.hpp>
#include <Alpha/Engine/MeshRenderer.hpp>
#include <Alpha/Engine/Primitive3D.hpp>
#include <Alpha/Engine/SkinnedMeshRenderer.hpp>
#include <Alpha/Engine/SimulationFeatures.hpp>
#if ALPHA_HAS_CHARACTER_LOD
#include <Alpha/Engine/CharacterLod.hpp>
#endif
#include <cstring>
#include <new>
#include <utility>

namespace Alpha::Engine {

namespace detail {
struct NoWorldAssets {
    bool pending(unsigned) const { return false; }
    Status sync(unsigned, unsigned, auto) { return {}; }
    Result<bool> wake(unsigned, unsigned, auto) { return true; }
    void drop(unsigned) {}
};

// Visit live component values, including restored edits and runtime spawns.
// No lookup or decoded data is retained for application-owned resources.
inline void worldAssetPaths(const auto& object, auto visit) {
    if constexpr (requires { object.template getComponent<MeshRenderer>(); }) {
        if (auto* mesh = object.template getComponent<MeshRenderer>()) visit(mesh->model.path.c_str());
#if !ALPHA_PS1 || ALPHA_SCENE_MESH_LOD
        if (auto* lod = object.template getComponent<MeshLod>()) {
            visit(lod->medium.path.c_str());
            visit(lod->distant.path.c_str());
        }
#endif
        auto paint = [&](const Material& m) {
            visit(m.source.c_str());
            visit(m.texture.c_str());
            for (auto& parameter : m.parameters)
                if (parameter.kind == MaterialParameter::Kind::Texture) visit(parameter.path.c_str());
        };
        if constexpr (requires { object.material(); }) {
            if (auto m = object.material(); m && *m) paint(**m);
        } else if (auto* m = object.template getComponent<Material>()) paint(*m);
#if !ALPHA_PS1 || ALPHA_SCENE_MULTI_RENDERER
        if (auto* child = object.template getComponent<Levels::PrimitiveMaterial>()) paint(child->value);
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_ANIMATION
        if (auto* skin = object.template getComponent<SkinnedMeshRenderer>())
            for (char ch : skin->material)
                if (!ch) { visit(skin->material); break; }
#endif
#if ALPHA_HAS_CHARACTER_LOD
        if (auto* lod = object.template getComponent<CharacterLod>(); lod && lod->valid() && lod->impostorMaterial[0])
            visit(lod->impostorMaterial);
#endif
    }
}
} // namespace detail

// The tail of each acquired prefix holds at most two pending keys. Publish
// in list order even if the second worker finishes decoding first.
template <unsigned Slots, class Loader, class Companion = void> class WorldAssets {
    static_assert(Slots > 0);
    static constexpr unsigned empty = ~0u;
    struct Slot {
        unsigned id{empty}, count{};
        unsigned char loading{};
        bool retain{};
        unsigned char cancelled{};
        unsigned ready() const {
            if constexpr (std::is_void_v<Companion>) return count - loading;
            else return count - loading - cancelled;
        }
    } slots_[Slots];
    const WorldAssetPlan* plan_{};
    // One compact allocation for each traveller with stream-owned assets.
    // An entry may outlive the source slot, but never points into the ECS.
    struct Claim {
        struct Key { unsigned index; bool ready, seen; };
        Claim* next;
        unsigned owner, region, count;
        auto keys() { return std::span{reinterpret_cast<Key*>(this+1), count}; }
        bool owns(unsigned key, bool readyOnly = false) {
            for (auto item : keys()) if (item.index == key && (!readyOnly || item.ready)) return true;
            return false;
        }
    };
    Claim* claims_{};
    unsigned loading_{empty};
    bool changed_{}, cancelling_{}, drainingDetail_{};
    detail::AssetTransfers<Loader, Companion> transfers_;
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
            if (s.id != empty && owns(plan_->region(s.id).first(s.ready()), key)) return true;
        for (auto* c = claims_; c; c = c->next)
            if (c->owns(key, true)) return true;
        return false;
    }
    void publish(unsigned key) {
        for (auto* c = claims_; c; c = c->next)
            for (auto& item : c->keys()) if (item.index == key) item.ready = true;
    }
    void releaseClaim(Claim* c) {
        for (auto item : c->keys())
            if (item.ready && !optional(plan_->assets[item.index]) && !held(item.index))
                transfers_.release(item.index);
        detail::resourceArena().release(c);
        changed_ = true;
    }
    Claim** lookup(unsigned owner) {
        auto** link = &claims_;
        while (*link && (*link)->owner != owner) link = &(*link)->next;
        return link;
    }
    void dependencies(auto enumerate, auto emit) const {
        auto path = [&](const char* name) {
            if (!name || !*name) return;
            auto key = detail::assetKey(plan_->assets, name);
            if (key != empty) return emit(key);
            auto aliases = plan_->materials;
            unsigned first{}, last = unsigned(aliases.size());
            while (first < last) {
                unsigned mid = first + (last - first) / 2;
                if (std::strcmp(aliases[mid].path, name) < 0) first = mid + 1;
                else last = mid;
            }
            for (; first < aliases.size() && !std::strcmp(aliases[first].path, name); ++first)
                emit(aliases[first].texture);
        };
        enumerate([&](const auto& object) { detail::worldAssetPaths(object, path); });
    }
    bool fits(unsigned id, std::span<const unsigned> selected) const {
        unsigned ram = plan_->ramBudget - transfers_.overhead(), vram = plan_->vramBudget, scratch{};
        auto charge = [&](unsigned key) {
            const auto& asset = plan_->assets[key];
            if (optional(asset)) return true;
            auto bytes = transfers_.scratch(asset);
            if (bytes > scratch) scratch = bytes;
            if (asset.ram() > ram || asset.vram() > vram) return false;
            ram -= asset.ram();
            vram -= asset.vram();
            return true;
        };
        // Selection is closest first. Charge shared dependencies only once.
        for (unsigned i = 0; i <= selected.size(); ++i) {
            for (auto key : plan_->region(i == selected.size() ? id : selected[i])) {
                bool shared = false;
                for (unsigned j = 0; j < i && !shared; ++j)
                    shared = owns(plan_->region(selected[j]), key);
                if (!shared && !charge(key)) return false;
            }
        }
        auto included = [&](unsigned region) {
            if (region == id) return true;
            for (auto i : selected) if (i == region) return true;
            return false;
        };
        for (auto* c = claims_; c; c = c->next) if (included(c->region))
            for (auto item : c->keys()) {
                auto key = item.index;
                bool shared = owns(plan_->region(id), key);
                for (auto i : selected) if (owns(plan_->region(i), key)) shared = true;
                for (auto* other = claims_; !shared && other != c; other = other->next)
                    shared = included(other->region) && other->owns(key);
                if (!shared && !charge(key)) return false;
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
        const bool pending = waiting();
        drainingDetail_ = pending && details_.busy();
        busy |= pending;
        if (busy && !details_.busy()) return details_.expire();
        details_.update(transfers_, plan_->assets, plan_->work, busy);
    }

    Result<bool> prepare(unsigned id, bool cancel) {
        if (loading_ != empty) return cancel;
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
        while (s.loading) {
            if (!frame.available()) return false;
            const auto key = list[s.count - s.loading];
            ++frame.count;
            auto done = transfers_.poll(key, cancel);
            if (!done || !*done) return done;
            --s.loading;
            if (!cancel) publish(key);
            else if constexpr (!std::is_void_v<Companion>) ++s.cancelled;
        }
        if (cancel) return true;
        while (s.count < list.size()) {
            const auto key = list[s.count];
            const auto& file = plan_->assets[key];
            if (optional(file) || held(key)) { ++s.count; continue; }
            if constexpr (reuse)
                if (details_.reclaim(transfers_, key)) { ++s.count; publish(key); continue; }
            if (!frame.available()) return false;
            if constexpr (demand || reuse)
                if (!details_.makeRoom(transfers_, file, frame, [list](unsigned k) { return owns(list, k); }))
                    return false;
            ++frame.count;
            auto started = transfers_.begin(key);
            if (!started) return fail(started.error());
            ++s.count;
            s.loading = 1;
            if constexpr (!std::is_void_v<Companion>) {
                if (s.count == list.size() || !frame.available()) return false;
                const auto next = list[s.count];
                const auto& item = plan_->assets[next];
                if (optional(item) || held(next) || !transfers_.fits(item)) return false;
                if constexpr (demand || reuse) if (details_.status(next) != AssetState::Unknown) return false;
                ++frame.count;
                if (auto companion = transfers_.begin(next, true); !companion) return fail(companion.error());
                ++s.count;
                ++s.loading;
            }
            return false;
        }
        return true;
    }
    void release(unsigned id) {
        for (auto& s : slots_) {
            if (s.id != id) continue;
            if (s.loading) { transfers_.finish(); s.loading = 0; }
            s.cancelled = 0;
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
        if (plan_) transfers_.relocate(runtime);
    }

    Status open(auto& runtime, const WorldAssetPlan& plan, unsigned count) {
        if (plan_ || !count || plan.offsets.empty() || plan.offsets.size() - 1 != count ||
            plan.offsets.front() || plan.offsets.back() != plan.indices.size())
            return fail("Invalid world asset table");
        const char* previous{};
        for (const auto& binding : plan.materials) {
            if (!detail::validRegion({binding.path, {}, 1, 1}) ||
                (previous && std::strcmp(previous, binding.path) > 0) ||
                binding.texture >= plan.assets.size() || plan.assets[binding.texture].kind != WorldAssetKind::Texture)
                return fail("Invalid world material binding");
            previous = binding.path;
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
        resetTravellers();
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
    // The enumerator supplies the root and its children. Duplicated texture
    // references are cheap and steady-state updates allocate nothing.
    Status sync(unsigned owner, unsigned region, auto enumerate) {
        if (!plan_) return {};
        if (!owner || region >= plan_->offsets.size() - 1) return fail("Invalid traveller assets");
        auto** link = lookup(owner);
        auto* old = *link;
        unsigned count{};
        bool same = true;
        if (old) for (auto& item : old->keys()) item.seen = false;
        dependencies(enumerate, [&](unsigned key) {
            if (count != ~0u) ++count;
            if (old) for (auto& item : old->keys())
                if (item.index == key) { item.seen = true; return; }
            same = false;
        });
        if (old) for (auto item : old->keys()) same &= item.seen;
        if (same) {
            if (!old || old->region == region) return {};
            const auto previous = std::exchange(old->region, region);
            if (!fits(region, {})) {
                old->region = previous;
                return fail("Traveller and destination exceed world asset budget");
            }
            changed_ = true;
            return {};
        }
        if (!count) { drop(owner); return {}; }
        if (count > (~0u - sizeof(Claim)) / sizeof(typename Claim::Key)) return fail("Too many traveller assets");
        auto* memory = detail::resourceArena().allocate(unsigned(sizeof(Claim) + count * sizeof(typename Claim::Key)));
        if (!memory) return fail("Cannot reserve traveller assets");
        auto* claim = ::new (memory) Claim{old ? old->next : nullptr, owner, region, 0};
        auto* keys = reinterpret_cast<Claim::Key*>(claim + 1);
        unsigned visited{};
        dependencies(enumerate, [&](unsigned key) {
            if (visited == ~0u || ++visited > count) return;
            if (claim->owns(key)) return;
            ::new (keys + claim->count++) Claim::Key{key, optional(plan_->assets[key]) || held(key), false};
        });
        if (visited != count) {
            detail::resourceArena().release(claim);
            return fail("Traveller assets changed during enumeration");
        }
        *link = claim;
        if (!fits(region, {})) {
            *link = old;
            detail::resourceArena().release(claim);
            return fail("Traveller and destination exceed world asset budget");
        }
        if (old) releaseClaim(old);
        changed_ = true;
        return {};
    }
    bool pending(unsigned owner) {
        if (auto* c = *lookup(owner))
            for (auto item : c->keys()) if (!item.ready) return true;
        return false;
    }
    Result<bool> wake(unsigned owner, unsigned region, auto enumerate) {
        if (auto s = sync(owner, region, enumerate); !s) return fail(s.error());
        return !pending(owner);
    }
    void drop(unsigned owner) {
        auto** link = lookup(owner);
        if (auto* claim = *link) {
            *link = claim->next;
            releaseClaim(claim);
        }
    }
    void resetTravellers() {
        if (loading_ != empty) {
            transfers_.finish();
            transfers_.release(loading_);
            loading_ = empty;
        }
        while (claims_) drop(claims_->owner);
        changed_ = cancelling_ = drainingDetail_ = false;
    }
    bool changed() { return std::exchange(changed_, false); }
    bool waiting() const {
        if (loading_ != empty) return true;
        for (auto* c = claims_; c; c = c->next)
            for (auto item : c->keys()) if (!item.ready) return true;
        return false;
    }
    // Traveller and detail requests use the primary channel exclusively.
    Status advance(bool busy) {
        if (!plan_) return {};
        if (loading_ != empty) {
            bool cancel = true;
            for (auto* c = claims_; c; c = c->next)
                if (c->owns(loading_)) { cancel = false; break; }
            transfers_.operations(1);
            cancelling_ |= cancel;
            auto done = transfers_.poll(loading_, cancelling_);
            if (done && !*done) return {};
            const auto key = std::exchange(loading_, empty);
            if (!done) transfers_.finish();
            if (std::exchange(cancelling_, false) || !done) transfers_.release(key);
            else publish(key);
            if (!done) return fail(done.error());
            return {};
        }
        if (busy || !waiting()) return {};
        if constexpr (demand) if (std::exchange(drainingDetail_, false) || details_.busy()) return {};
        detail::AssetFrame frame(plan_->work);
        for (auto* c = claims_; c; c = c->next)
            for (auto item : c->keys()) if (!item.ready) {
                const auto key = item.index;
                if constexpr (reuse)
                    if (details_.reclaim(transfers_, key)) { publish(key); continue; }
                if constexpr (demand || reuse)
                    if (!details_.makeRoom(transfers_, plan_->assets[key], frame, [](unsigned) { return false; })) {
                        transfers_.operations(frame.count);
                        return {};
                    }
                transfers_.operations(frame.count + 1);
                if (auto s = transfers_.begin(key); !s) return s;
                loading_ = key;
                return {};
            }
        return {};
    }
    WorldAssetUsage usage() const {
        auto report = transfers_.usage();
        if constexpr (demand || reuse) details_.report(report);
        report.waiting += waiting();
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
            for (auto* c = claims_; c; c = c->next) if (c->region == id)
                for (auto item : c->keys()) {
                    if ((!item.ready && loading_ != item.index) || owns(plan_->region(id).first(s.count), item.index))
                        continue;
                    bool shared{};
                    for (auto* other = claims_; other != c; other = other->next)
                        if (other->region == id && other->owns(item.index)) { shared = true; break; }
                    if (shared) continue;
                    if constexpr (demand)
                        if (optional(plan_->assets[item.index]) && details_.status(item.index) != AssetState::Ready)
                            continue;
                    row.ram += plan_->assets[item.index].ram();
                    row.vram += plan_->assets[item.index].vram();
                    if (loading_ == item.index) row.ram += transfers_.staging();
                }
            break;
        }
        return row;
    }
};
} // namespace Alpha::Engine
