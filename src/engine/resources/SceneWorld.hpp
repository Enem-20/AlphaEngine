#pragma once
#include <Alpha/Engine/WorldChunk.hpp>
#include <Alpha/Engine/WorldStream.hpp>
#include <Alpha/Engine/WorldAssets.hpp>
#include <Alpha/Engine/WorldObjects.hpp>
#include <Alpha/Engine/detail/StreamModels.hpp>
#include <cstring>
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
};

struct WorldRegionUsage {
    unsigned chunk{}, assets{}, vram{}, state{}, objects{};
    bool pending{}, resident{}, prepared{};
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
        for (unsigned i = 0; i < level.count; ++i) {
            if (!level.sourceIds[i]) return fail("Invalid source ID");
            for (unsigned j = 0; j < i; ++j)
                if (level.sourceIds[i] == level.sourceIds[j]) return fail("Duplicate source ID");
        }
        auto resolve = [&](unsigned id) {
            for (unsigned i = 0; i < level.count; ++i)
                if (level.sourceIds[i] == id) return i;
            return none;
        };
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
          bool WithAssets = requires(RuntimeType& r) { r.resources(); }>
class SceneWorld {
    const WorldDefinition* world_{};
    detail::WorldBindings bindings_;
    RuntimeType* runtime_{};
    Scenes* scenes_{};
    struct Empty {};
    static constexpr bool lifecycle = requires(Scenes& scene, RuntimeType& runtime) {
        scene.spawnWorld(runtime, 0u, true);
        scene.releaseWorld(runtime, 0u);
        scene.restoredWorld(runtime, 0u);
    };
    [[no_unique_address]] std::conditional_t<lifecycle, detail::WorldObjects, Empty> objects_;
    detail::RegionBuffer eyes_;
    unsigned eyeCount_{};
    [[no_unique_address]] std::conditional_t<WithAssets, WorldAssets<Slots, detail::StreamModels<RuntimeType>>, Empty>
        assets_;
    WorldStream<Slots, Reader> stream_;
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
                objects_.clear(found->stateBudget);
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
            if constexpr (!lifecycle)
                for (unsigned i = 0; i < found->regions.size(); ++i)
                    activate(i, false);
        }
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

  public:
    SceneWorld() = default;
    SceneWorld(const SceneWorld&) = delete;
    SceneWorld& operator=(const SceneWorld&) = delete;
    ~SceneWorld() {
        scenes_ = nullptr;
        stream_.close();
    }

    Status update(RuntimeType& runtime, Scenes& scenes, std::span<const WorldDefinition> catalog, float dt = 0) {
        if (ready_ && (revision_ != scenes.revision() || scenes_ != &scenes || runtime_ != &runtime)) {
            // Old indices no longer address the retiring objects. Drain I/O
            // without dispatching leave callbacks into the new scene.
            scenes_ = nullptr;
            stream_.close();
            if constexpr (WithAssets) assets_.close();
            if constexpr (lifecycle) objects_.clear();
            eyes_.clear();
            world_ = nullptr;
            ready_ = false;
        }
        runtime_ = &runtime;
        scenes_ = &scenes;
        if (!ready_) {
            if (auto s = open(runtime, scenes, catalog); !s) return s;
        }
        if (!world_) return {};
        auto result = observe(runtime, scenes, dt);
#if ALPHA_PLAY_MODULE
        if constexpr (requires { FrameCapture::world(runtime.draw()); })
            if (result)
                if (auto* trace = FrameCapture::world(runtime.draw())) trace->trace(*this, *world_);
#endif
        return result;
    }
    StreamUsage usage() const { return world_ ? stream_.usage() : StreamUsage{}; }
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
        if (row.resident)
            for (auto slot : bindings_.region(*world_, id))
                row.objects += scenes_->object(*runtime_, slot) != nullptr;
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
    void each(auto&& visit) const {
        stream_.each([&](unsigned id, auto bytes) {
            if (auto chunk = WorldChunk::open(bytes)) visit(id, *chunk);
        });
    }
};

template <class RuntimeType, class Scenes, bool WithAssets>
using WorldSession = SceneWorld<RuntimeType, Scenes, 4, detail::WorldReader, WithAssets>;

} // namespace Alpha::Engine
