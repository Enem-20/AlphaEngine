#pragma once
#include <Alpha/Engine/WorldChunk.hpp>
#include <Alpha/Engine/WorldStream.hpp>
#include <Alpha/Engine/WorldAssets.hpp>
#include <Alpha/Engine/detail/StreamModels.hpp>
#include <cstring>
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
};

namespace detail {
class WorldBindings {
#if ALPHA_PS1
    using Slot = std::conditional_t<(GameLimits::objects <= 256), unsigned char,
                                    std::conditional_t<(GameLimits::objects <= 65536), unsigned short, unsigned>>;
    packed::List<Slot, GameLimits::objects> indices_;
#else
    std::vector<unsigned> indices_;
#endif
  public:
    static constexpr unsigned none = ~0u;
    unsigned focus{none};
    unsigned operator[](unsigned i) const { return indices_[i]; }

    Status bind(const WorldDefinition& world, const auto& level) {
        if (world.regions.empty() || world.offsets.size() != world.regions.size() + 1 || world.offsets.front() ||
            world.offsets.back() != world.managed.size() || world.managed.size() > level.count ||
            (level.count && !level.sourceIds))
            return fail("World data does not match scene. Rebuild world");
        for (unsigned i = 1; i < world.offsets.size(); ++i)
            if (world.offsets[i] < world.offsets[i - 1]) return fail("Invalid world offsets");
        focus = none;
#if ALPHA_PS1
        if (level.count > GameLimits::objects || !indices_.resize(unsigned(world.managed.size())))
            return fail("World object budget exceeded");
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
        indices_.resize(world.managed.size());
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
        for (unsigned i = 0; i < world.managed.size(); ++i) {
            auto slot = resolve(world.managed[i]);
            if (slot == none || slot == focus) return fail("World object missing or invalid. Rebuild world");
#if ALPHA_PS1
            for (unsigned previous = 0; previous < i; ++previous)
                if (indices_[previous] == slot) return fail("Duplicate world object");
#else
            lookup.erase(world.managed[i]);
#endif
            indices_[i] = slot;
        }
        return {};
    }
};
} // namespace detail

// One instance per scene session. It never owns GameObjects. Only static entries
// in the generated manifest participate, so cameras and dynamic actors keep ticking.
template <class RuntimeType, class Scenes, unsigned Slots = 4, class Reader = detail::WorldReader,
          bool WithAssets = requires(RuntimeType& r) { r.resources(); }>
class SceneWorld {
    const WorldDefinition* world_{};
    detail::WorldBindings bindings_;
    RuntimeType* runtime_{};
    Scenes* scenes_{};
    struct Empty {};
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
            RegionHooks hooks{this,
                              [](void* p, unsigned i, std::span<const unsigned char> b) {
                                  return static_cast<SceneWorld*>(p)->enter(i, b);
                              },
                              [](void* p, unsigned i) { static_cast<SceneWorld*>(p)->activate(i, false); }};
            const RegionPreparation* stage{};
            if (found->assets) {
                if constexpr (WithAssets) {
                    if (auto s = assets_.open(runtime, *found->assets, unsigned(found->regions.size())); !s) return s;
                    stage = assets_.stage();
                } else
                    return fail("Asset streaming is disabled for this world");
            }
            if (auto s = stream_.open(runtime, found->regions, hooks, found->budget, stage); !s) {
                if constexpr (WithAssets) assets_.close();
                return s;
            }
            world_ = found;
            for (unsigned i = 0; i < found->regions.size(); ++i) activate(i, false);
        }
        revision_ = scenes.revision();
        ready_ = true;
        return {};
    }

  public:
    SceneWorld() = default;
    SceneWorld(const SceneWorld&) = delete;
    SceneWorld& operator=(const SceneWorld&) = delete;
    ~SceneWorld() {
        scenes_ = nullptr;
        stream_.close();
    }

    Status update(RuntimeType& runtime, Scenes& scenes, std::span<const WorldDefinition> catalog) {
        if (ready_ && (revision_ != scenes.revision() || scenes_ != &scenes || runtime_ != &runtime)) {
            // Old indices no longer address the retiring objects. Drain I/O
            // without dispatching leave callbacks into the new scene.
            scenes_ = nullptr;
            stream_.close();
            if constexpr (WithAssets) assets_.close();
            world_ = nullptr;
            ready_ = false;
        }
        runtime_ = &runtime;
        scenes_ = &scenes;
        if (!ready_) {
            if (auto s = open(runtime, scenes, catalog); !s) return s;
        }
        if (!world_) return {};
        auto eye = world_->fallback;
        auto focus = bindings_.focus;
        if (focus == detail::WorldBindings::none && !world_->flat) {
            auto camera = scenes.camera(runtime);
            if (camera >= 0) focus = unsigned(camera);
        }
        if (focus != detail::WorldBindings::none)
            if (auto* actor = scenes.object(runtime, focus)) eye = actor->transform().position;
        if (world_->flat) eye.z = 0;
        return stream_.update(runtime, eye);
    }
    StreamUsage usage() const { return world_ ? stream_.usage() : StreamUsage{}; }
    WorldAssetUsage assetUsage() const {
        if constexpr (WithAssets)
            return assets_.usage();
        else
            return {};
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
