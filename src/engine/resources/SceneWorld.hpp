#pragma once
#include <Alpha/Engine/WorldChunk.hpp>
#include <Alpha/Engine/WorldStream.hpp>
#include <Alpha/Engine/WorldAssets.hpp>
#include <Alpha/Engine/detail/WorldArchive.hpp>
#include <Alpha/Engine/detail/StreamModels.hpp>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <new>
#include <utility>
#if ALPHA_PLAY_MODULE
#include <Alpha/Engine/FrameCapture.hpp>
#endif
#if ALPHA_PS1
#include <Alpha/Engine/GameList.hpp>
#else
#include <unordered_map>
#include <vector>
#endif

namespace Alpha::Engine {

// Views into generated data. Only the enabled world's object map needs RAM.
struct WorldDefinition {
    const char* scene;
    std::span<const WorldRegion> regions;
    std::span<const unsigned> managed, offsets;
    Vec3 fallback;
    unsigned focusId, budget;
    bool flat;
    const WorldAssetPlan* assets{};
    std::span<const unsigned> interests{};
    unsigned stateBudget{GameLimits::streamBytes};
    WorldStreamPolicy streaming{};
    unsigned revision{};
};

struct WorldRegionUsage {
    unsigned chunk{}, assets{}, vram{}, state{}, objects{};
    bool pending{}, resident{}, prepared{};
};

// Temporary scene storage for transactional level changes. On fixed-memory
// platforms the inactive level occupies arena space only during restoration.
template<class T> class WorldLevelStage {
    T* value_{};
public:
    WorldLevelStage() = default;
    WorldLevelStage(const WorldLevelStage&) = delete;
    WorldLevelStage& operator=(const WorldLevelStage&) = delete;
    ~WorldLevelStage() { reset(); }
    T* get() const { return value_; }
    T* create() {
        static_assert(alignof(T) <= alignof(std::max_align_t));
        if (value_) return nullptr;
        auto* storage = detail::sceneArena().allocate(sizeof(T));
        if (storage) value_ = ::new (storage) T{};
        return value_;
    }
    void reset() {
        if (!value_) return;
        value_->~T();
        detail::sceneArena().release(std::exchange(value_, nullptr));
    }
};

struct WorldStateUsage {
    unsigned active{}, history{}, budget{};
    unsigned available() const { return budget - history - active; }
};

namespace detail {
class WorldBindings {
#if ALPHA_PS1
    using Slot = std::conditional_t<(GameLimits::objects <= 256), unsigned char,
                                    std::conditional_t<(GameLimits::objects <= 65536), unsigned short, unsigned>>;
    packed::List<Slot, GameLimits::objects> indices_;
#else
    using Slot = unsigned;
    std::vector<unsigned> indices_;
#endif
  public:
    static constexpr unsigned none = ~0u;
    unsigned focus{none};
    unsigned operator[](unsigned i) const { return indices_[i]; }
    auto region(const WorldDefinition& world, unsigned id) const {
        return std::span<const Slot>{indices_.data(), indices_.size()}.subspan(
            world.offsets[id], world.offsets[id + 1] - world.offsets[id]);
    }

    Status bind(const WorldDefinition& world, const auto& level) {
        if (world.regions.empty() || world.offsets.size() != world.regions.size() + 1 || world.offsets.front() ||
            world.offsets.back() != world.managed.size() || world.managed.size() > level.count ||
            (level.count && !level.sourceIds))
            return fail("World data does not match scene. Rebuild world");
        for (unsigned i = 1; i < world.offsets.size(); ++i)
            if (world.offsets[i] < world.offsets[i - 1]) return fail("Invalid world offsets");
        if (world.interests.size() > level.count - world.managed.size()) return fail("Too many world observers");
        const unsigned total = unsigned(world.managed.size() + world.interests.size());
        focus = none;
#if ALPHA_PS1
        if (level.count > GameLimits::objects || !indices_.resize(total)) return fail("World object budget exceeded");
        auto resolve = [&](unsigned id) {
            if constexpr (requires { level.sourceSlot(id); }) {
                const auto slot = level.sourceSlot(id);
                return slot < level.count ? slot : none;
            }
            for (unsigned i = 0; i < level.count; ++i)
                if (level.sourceIds[i] == id) return i;
            return none;
        };
        for (unsigned i = 0; i < level.count; ++i) {
            if (!level.sourceIds[i]) return fail("Invalid source ID");
            if (resolve(level.sourceIds[i]) != i) return fail("Duplicate source ID");
        }
#else
        indices_.resize(total);
        std::unordered_map<unsigned, unsigned> lookup;
        lookup.reserve(level.count);
        for (unsigned i = 0; i < level.count; ++i)
            if (!level.sourceIds[i] || !lookup.emplace(level.sourceIds[i], i).second)
                return fail("Invalid or duplicate source ID");
        auto resolve = [&](unsigned id) {
            auto found = lookup.find(id);
            return found == lookup.end() ? none : found->second;
        };
#endif
        if (world.focusId) {
            focus = resolve(world.focusId);
            if (focus == none) return fail("World focus missing. Rebuild world");
        }
        for (unsigned i = 0; i < total; ++i) {
            const bool managed = i < world.managed.size();
            auto id = managed ? world.managed[i] : world.interests[i - world.managed.size()];
            auto slot = resolve(id);
            if (slot == none || (managed && slot == focus))
                return fail("World object missing or invalid. Rebuild world");
#if ALPHA_PS1
            for (unsigned previous = 0; previous < i; ++previous)
                if (indices_[previous] == slot) return fail("Duplicate world object");
#else
            lookup.erase(id);
#endif
            indices_[i] = slot;
        }
        return {};
    }
};
} // namespace detail

// One session per scene, with region-owned object state. Scenes owns the live
// objects and provides the lifecycle hooks. Legacy hosts can still toggle activity.
template <class RuntimeType, class Scenes, unsigned Slots = 4, class Reader = detail::WorldReader,
          bool WithAssets = requires(RuntimeType& r) { r.resources(); },
          bool lifecycle = requires(Scenes& s, RuntimeType& r) {
              s.spawnWorld(r, 0u, true); s.releaseWorld(r, 0u); s.restoredWorld(r, 0u);
          }, unsigned Reads = 1>
class SceneWorld {
    const WorldDefinition* world_{};
    detail::WorldBindings bindings_;
    RuntimeType* runtime_{};
    Scenes* scenes_{};
    struct Empty {};
    static constexpr bool saves = lifecycle && requires(RuntimeType& r, SaveExtension& e) { r.attachSaveExtension(e); };
    friend class detail::WorldArchive<RuntimeType>;
    [[no_unique_address]] std::conditional_t<lifecycle, detail::WorldState, Empty> objects_;
    [[no_unique_address]] std::conditional_t<lifecycle, detail::WorldHistory, Empty> history_;
    [[no_unique_address]] std::conditional_t<saves, detail::WorldArchive<RuntimeType>, Empty> archive_;
    std::span<const WorldDefinition> catalog_;
    bool switching_{}, restored_{};
    static constexpr unsigned stateLimit = GameLimits::worldStateBytes;
    detail::RegionBuffer eyes_;
    unsigned eyeCount_{};
    using Companion = std::conditional_t<(Reads > 1), detail::StreamModels<RuntimeType, true>, void>;
    [[no_unique_address]] std::conditional_t<WithAssets, WorldAssets<Slots, detail::StreamModels<RuntimeType>, Companion>, detail::NoWorldAssets>
        assets_;
    WorldStream<Slots, Reader, Reads> stream_;
    unsigned revision_{};
    bool ready_{};

    void activate(unsigned region, bool enabled) {
        if (!scenes_) return;
        for (unsigned i = world_->offsets[region]; i < world_->offsets[region + 1]; ++i)
            if (auto* obj = scenes_->object(*runtime_, bindings_[i])) obj->setActive(enabled);
    }
    Status enter(unsigned region, std::span<const unsigned char> bytes) {
        auto chunk = WorldChunk::open(bytes);
        if (!chunk) return fail(chunk.error());
        auto start = world_->offsets[region];
        if (chunk->region() != region || chunk->objectCount() != world_->offsets[region + 1] - start)
            return fail("World chunk has stale membership");
        for (unsigned i = 0; i < chunk->objectCount(); ++i)
            if (world_->managed[start + i] != chunk->object(i)) return fail("World chunk ID mismatch");
        if constexpr (lifecycle)
            return objects_.enter(region, *runtime_, *scenes_, bindings_.region(*world_, region));
        else
            activate(region, true);
        return {};
    }
    Status open(RuntimeType& runtime, Scenes& scenes, std::span<const WorldDefinition> catalog) {
        const auto& level = scenes.currentLevel();
        if (!level.name) return fail("World scene name missing");
        const WorldDefinition* found{};
        for (auto& entry : catalog) {
            if (!entry.scene || std::strcmp(entry.scene, level.name)) continue;
            if (found) return fail("Multiple worlds target one scene");
            found = &entry;
        }
        if (found) {
            if (auto s = bindings_.bind(*found, level); !s) return s;
            eyes_.clear();
            eyeCount_ = 0;
            const auto capacity = found->interests.empty() ? 1u : unsigned(found->interests.size());
            constexpr unsigned stride = sizeof(WorldObserver) + sizeof(unsigned);
            if (capacity > ~0u / stride || !eyes_.allocate(capacity * stride))
                return fail("Cannot allocate observer list");
            RegionHooks hooks{this,
                              [](void* p, unsigned i, std::span<const unsigned char> b) {
                                  return static_cast<SceneWorld*>(p)->enter(i, b);
                              },
                              [](void* p, unsigned i) { static_cast<SceneWorld*>(p)->activate(i, false); }};
            if constexpr (lifecycle) {
                const unsigned available = stateLimit - history_.bytes();
                if (!restored_) objects_.clear(std::min(available, found->stateBudget));
                if (!restored_ && history_.bytes()) {
                    const auto key = detail::worldKey(*found);
                    auto stored = history_.get(key);
                    if (!stored.empty()) {
                        FixedReader in(stored.data(), unsigned(stored.size()), key);
                        if (auto s = objects_.read(in, *found, bindings_, level, available, true); !s) return s;
                        if (auto s = in.finish(); !s) return s;
                    }
                }
                hooks.leave = nullptr;
                hooks.retire = [](void* p, unsigned i) {
                    auto& s = *static_cast<SceneWorld*>(p);
                    return s.objects_.retire(i, *s.runtime_, *s.scenes_, s.bindings_.region(*s.world_, i));
                };
            }
            const RegionPreparation* stage{};
            if (found->assets) {
                if constexpr (WithAssets) {
                    if (auto s = assets_.open(runtime, *found->assets, unsigned(found->regions.size())); !s) return s;
                    stage = assets_.stage();
                } else
                    return fail("Asset streaming is disabled for this world");
            }
            if (auto s = stream_.open(runtime, found->regions, hooks, found->budget, stage, found->streaming); !s) {
                if constexpr (WithAssets) assets_.close();
                return s;
            }
            world_ = found;
            if constexpr (lifecycle) {
                if (history_.bytes()) history_.erase(detail::worldKey(*found));
                objects_.resizeBudget(std::min(stateLimit - history_.bytes(), found->stateBudget));
            }
            if constexpr (!lifecycle)
                for (unsigned i = 0; i < found->regions.size(); ++i)
                    activate(i, false);
        }
        restored_ = false;
        revision_ = scenes.revision();
        ready_ = true;
        return {};
    }

    Status observe(RuntimeType& runtime, Scenes& scenes, float dt) {
        const auto capacity = world_->interests.empty() ? 1u : unsigned(world_->interests.size());
        auto* views = reinterpret_cast<WorldObserver*>(eyes_.data);
        auto* sources = reinterpret_cast<unsigned*>(views + capacity);
        bool changed = false;
        unsigned count = 0;
        auto sample = [&](unsigned slot, Vec3 p) {
            if (world_->flat) p.z = 0;
            // Never derive velocity from a different camera, a disabled actor,
            // or a previous fallback when the compact observer list changes.
            const bool same = count < eyeCount_ && slot == sources[count];
            auto view = same ? stream_.track(p, views[count].position, dt) : WorldObserver{p};
            auto equal = [](Vec3 a, Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
            if (!same || !equal(p, views[count].position) || !equal(view.travel, views[count].travel)) changed = true;
#if !ALPHA_PS1
            else if (view.horizonFraction != views[count].horizonFraction) changed = true;
#endif
            views[count] = view;
            sources[count++] = slot;
        };
        auto observer = [&](unsigned slot) {
            auto* actor = scenes.object(runtime, slot);
            if (!actor) return;
            if constexpr (requires { actor->active(); })
                if (!actor->active()) return;
            sample(slot, actor->transform().position);
        };
        if (!world_->interests.empty()) {
            for (unsigned i = 0; i < world_->interests.size(); ++i)
                observer(bindings_[unsigned(world_->managed.size()) + i]);
        } else {
            auto focus = bindings_.focus;
            if (focus == detail::WorldBindings::none && !world_->flat) {
                auto camera = scenes.camera(runtime);
                if (camera >= 0) focus = unsigned(camera);
            }
            if (focus != detail::WorldBindings::none) observer(focus);
        }
        if (!count) sample(detail::WorldBindings::none, world_->fallback);
        changed |= count != eyeCount_;
        eyeCount_ = count;
        return stream_.updateObservers(runtime, {views, count}, changed);
    }

    void close() {
        ready_ = false;
        restored_ = false;
        auto* scenes = scenes_;
        scenes_ = nullptr;
        stream_.close();
        scenes_ = scenes;
        if constexpr (WithAssets) assets_.close();
        if constexpr (lifecycle) objects_.clear();
        eyes_.clear();
        world_ = nullptr;
    }
    Status ensure() {
        if (switching_) return fail("World transition in progress");
        if (ready_ && revision_ != scenes_->revision()) close();
        if (!ready_) return open(*runtime_, *scenes_, catalog_);
        return {};
    }
    void relocate(RuntimeType& runtime) noexcept {
        runtime_ = &runtime;
        if constexpr (WithAssets) assets_.relocate(runtime);
    }
    Status connect(RuntimeType& runtime, Scenes& scenes, std::span<const WorldDefinition> catalog) {
        if (!accepts(runtime, scenes)) return fail("World session already belongs to another runtime or scene");
        if constexpr (saves && requires { scenes.reserveWorldHandles(0u); }) {
            if (runtime_ != &runtime)
                if (auto s = archive_.attach(runtime, *this); !s) return s;
        }
        runtime_ = &runtime;
        scenes_ = &scenes;
        catalog_ = catalog;
        return {};
    }
    Status writeSave(FixedWriter& out) {
        if (auto s = ensure(); !s) return s;
        return archive_.write(out, *runtime_, *scenes_, world_, bindings_, objects_, history_);
    }
    Status stageSave(FixedReader& in) {
        if (auto s = ensure(); !s) return s;
        return archive_.stage(in, *runtime_, *scenes_, world_, bindings_, catalog_, stateUsage().available());
    }
    void finishSave(bool commit) {
        if (commit && archive_.changingLevel()) {
            close();
            restored_ = true;
        } else if (commit) {
            if constexpr (WithAssets) assets_.resetTravellers();
            stream_.invalidate();
            eyeCount_ = 0;
        }
        archive_.finish(commit, *runtime_, *scenes_, objects_, history_);
        if (commit && world_)
            objects_.resizeBudget(std::min(stateLimit - history_.bytes(), world_->stateBudget));
    }

  public:
    SceneWorld() = default;
    SceneWorld(const SceneWorld&) = delete;
    SceneWorld& operator=(const SceneWorld&) = delete;
    ~SceneWorld() {
        scenes_ = nullptr;
        stream_.close();
    }

    bool accepts(const RuntimeType& runtime, const Scenes& scenes) const noexcept {
        return !runtime_ || (runtime_ == &runtime && scenes_ == &scenes);
    }

    // Called while the old slots still address live objects. A failed
    // activation discards the pending checkpoint without changing the stream.
    Status prepareTransition(RuntimeType& runtime, Scenes& scenes, std::span<const WorldDefinition> catalog)
        requires lifecycle {
        if (switching_) return fail("World transition already pending");
        if (auto s = connect(runtime, scenes, catalog); !s) return s;
        if (restored_)
            if (auto s = ensure(); !s) return s;
        if (world_) {
            auto s = history_.store(detail::worldKey(*world_), world_->stateBudget, [&](FixedWriter& out) {
                return objects_.write(out, runtime, scenes, *world_, bindings_);
            }, stateLimit - objects_.usage().bytes);
            if (!s) return s;
        }
        switching_ = true;
        return {};
    }
    void finishTransition(bool commit) requires lifecycle {
        if (!switching_) return;
        switching_ = false;
        if (commit) close();
        else if (world_) history_.erase(detail::worldKey(*world_));
    }
    unsigned historyBytes() const requires lifecycle { return history_.bytes(); }
    WorldStateUsage stateUsage() const requires lifecycle {
        return {objects_.usage().bytes, history_.bytes(), stateLimit};
    }

    // Only opt-in travellers pay for position checks. Authored branches
    // stay atomic; their descendants cannot travel on their own.
    Status follow(unsigned sourceId) requires lifecycle {
        if (!world_ || switching_) return fail("No active world");
        return objects_.follow(sourceId, *runtime_, *scenes_, *world_, bindings_);
    }
    Status track(unsigned key, auto& object) requires lifecycle {
        if (!world_ || switching_) return fail("No active world");
        const auto& level = scenes_->currentLevel();
        if constexpr (requires { level.sourceSlot(key); }) {
            if (level.sourceSlot(key) < level.count) return fail("Traveller key is an authored ID");
        } else {
            for (unsigned i = 0; i < level.count; ++i)
                if (level.sourceIds[i] == key) return fail("Traveller key is an authored ID");
        }
        for (unsigned i = level.count; i < scenes_->objectCount(); ++i)
            if (scenes_->object(*runtime_, i) == &object)
                return objects_.track(key, ~0u, object, *world_);
        return fail("Track an object created with scenes.spawn");
    }
    bool tracked(unsigned key) const requires lifecycle {
        return world_ && objects_.actors().tracked(key);
    }
    auto* find(unsigned key) const requires lifecycle {
        return world_ ? objects_.actors().find(*runtime_, key) : nullptr;
    }
    Status update(RuntimeType& runtime, Scenes& scenes, std::span<const WorldDefinition> catalog, float dt = 0) {
        if (auto s = connect(runtime, scenes, catalog); !s) return s;
        if (auto s = ensure(); !s) return s;
        if (!world_) return {};
        if constexpr (lifecycle) {
            if (auto s = objects_.sync(runtime, scenes, *world_, assets_); !s) return s;
            if constexpr (WithAssets) if (assets_.changed()) stream_.refresh();
        }
        auto result = observe(runtime, scenes, dt);
        if constexpr (lifecycle) {
            if constexpr (WithAssets) {
                if (result) {
                    const auto usage = stream_.usage();
                    result = assets_.advance(usage.pending || usage.transitions);
                }
            }
            if (result) result = objects_.update(runtime, scenes, *world_,
                [&](unsigned i) { return !stream_.view(i).empty(); }, assets_);
        }
#if ALPHA_PLAY_MODULE
        if constexpr (requires { FrameCapture::world(runtime.draw()); })
            if (result)
                if (auto* trace = FrameCapture::world(runtime.draw())) trace->trace(*this, *world_);
#endif
        return result;
    }
    StreamUsage usage() const {
        auto result = world_ ? stream_.usage() : StreamUsage{};
        if constexpr (WithAssets && lifecycle) result.pending |= assets_.waiting();
        return result;
    }
    WorldObjectUsage objectUsage() const {
        if constexpr (lifecycle) return objects_.usage();
        return {};
    }
    WorldRegionUsage regionUsage(unsigned id) const {
        if (!world_ || id >= world_->regions.size()) return {};
        WorldRegionUsage row{};
        row.pending = stream_.pending(id);
        row.prepared = stream_.prepared(id);
        row.resident = !stream_.view(id).empty();
        row.chunk = stream_.bytes(id);
        if constexpr (lifecycle) row.state = objects_.bytes(id);
        if constexpr (WithAssets) {
            auto assets = assets_.regionUsage(id);
            row.assets = assets.ram;
            row.vram = assets.vram;
        }
        if constexpr (lifecycle) row.objects = objects_.actors().count(id);
        if (row.resident)
            for (auto slot : bindings_.region(*world_, id)) {
                if constexpr (lifecycle) if (objects_.actors().owns(slot)) continue;
                row.objects += scenes_->object(*runtime_, slot) != nullptr;
            }
        return row;
    }
    WorldAssetUsage assetUsage() const {
        if constexpr (WithAssets)
            return assets_.usage();
        else
            return {};
    }
    // Rebuild only when the resident set changes. An empty span queries the
    // exact size. The resulting triangles are independent of the stream.
    Result<unsigned> navigation(std::span<Physics::NavTriangle> output = {}) const {
        WorldChunk chunks[Slots];
        unsigned count = 0, total = 0;
        each([&](unsigned, const WorldChunk& chunk) {
            chunks[count++] = chunk;
            total += chunk.triangleCount();
        });
        if (output.empty()) return total;
        if (output.size() < total) return fail("Navigation triangle buffer too small");
        if (!WorldChunk::stitch({chunks, count}, output)) return fail("Incompatible resident navigation chunks");
        return total;
    }
    static constexpr unsigned navigationSlots = Slots;
    // Keep cache and output together across resident-set changes. Value
    // initialize cache on first use, after replacing either buffer or when
    // switching to another world. The return value counts rebuilt triangles.
    Result<unsigned> refreshNavigation(std::span<Physics::NavTriangle> output,
                                       std::span<WorldChunk::Resident> cache) const {
        WorldChunk chunks[Slots];
        unsigned count{}, built{};
        each([&](unsigned, const WorldChunk& chunk) { chunks[count++] = chunk; });
        if (!WorldChunk::refresh({chunks, count}, output, cache, built))
            return fail("Incompatible resident navigation cache");
        return built;
    }
    void each(auto&& visit) const {
        stream_.each([&](unsigned id, auto bytes) {
            if (auto chunk = WorldChunk::open(bytes)) visit(id, *chunk);
        });
    }
};

template <class RuntimeType, class Scenes, bool WithAssets>
using WorldSession = SceneWorld<RuntimeType, Scenes, GameLimits::worldSlots, detail::WorldReader,
                                WithAssets, true, GameLimits::worldReads>;

} // namespace Alpha::Engine
