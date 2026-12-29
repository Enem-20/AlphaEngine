#pragma once
#include <Alpha/Engine/SaveExtension.hpp>
#include <Alpha/Engine/detail/WorldHistory.hpp>
#include <Alpha/Engine/detail/WorldSaveLayout.hpp>
#include <type_traits>
#if !ALPHA_PS1
#include <unordered_set>
#endif
#include <utility>

namespace Alpha::Engine::detail {

// The ECS archive already owns every live object. Keep the slot map so a
// restored handle cannot accidentally refer to a different scene object.
// Stream-owned copies are handed back to the region loader after commit.
template<class RuntimeType>
class WorldArchive {
    using Handle = decltype(std::declval<RuntimeType&>().findObject(1u)->id());
    SaveExtension extension_;
    struct Pending {
        WorldHistory history;
        WorldState state;
        unsigned count{};
        unsigned level{~0u};
        Handle* ids() { return reinterpret_cast<Handle*>(this + 1); }
        unsigned char* streamed() { return reinterpret_cast<unsigned char*>(ids() + count); }
    };
    Pending* pending_{};

    void discard() {
        if (pending_) {
            pending_->~Pending();
            sceneArena().release(pending_);
            pending_ = nullptr;
        }
    }
public:
    WorldArchive() = default;
    WorldArchive(const WorldArchive&) = delete;
    WorldArchive& operator=(const WorldArchive&) = delete;
    ~WorldArchive() { discard(); }

    Status attach(RuntimeType& runtime, auto& session) {
        using Session = std::remove_reference_t<decltype(session)>;
        extension_.detach();
        extension_.bind(&session,
            [](void* ptr, FixedWriter& out) { return static_cast<Session*>(ptr)->writeSave(out); },
            [](void* ptr, FixedReader& in) { return static_cast<Session*>(ptr)->stageSave(in); },
            [](void* ptr, bool commit) { static_cast<Session*>(ptr)->finishSave(commit); },
            [](void* ptr, void* runtime) noexcept {
                static_cast<Session*>(ptr)->relocate(*static_cast<RuntimeType*>(runtime));
            });
        return runtime.attachSaveExtension(extension_);
    }
    Status write(FixedWriter& out, RuntimeType& runtime, auto& scenes, const auto* world,
                 const auto& bindings, WorldState& state, const WorldHistory& history) const {
        const auto& level = scenes.currentLevel();
        const unsigned count = scenes.objectCount();
        if (auto s = WorldSaveLayout::write(out, level, world, count); !s) return s;
        for (unsigned i = 0; i < count; ++i) {
            if (i < level.count && !out.write(WorldSaveLayout::source(level, i))) return fail("World source ID");
            auto* obj = scenes.object(runtime, i);
            const Handle id = obj ? obj->id() : Handle{};
            if (auto s = out.write(id); !s) return s;
            if (i >= level.count) {
                bool actor{};
                if (id) state.actors().eachLive([&](auto h) { actor |= h == id; });
                if (auto s = out.write(actor); !s) return s;
            }
        }
        if (auto s = history.write(out); !s) return s;
        if (world) return state.write(out, runtime, scenes, *world, bindings);
        return {};
    }
    bool changingLevel() const { return pending_ && pending_->level != ~0u; }
    Status stage(FixedReader& in, RuntimeType& runtime, auto& scenes, const auto* world, const auto& bindings, auto catalog,
                 unsigned capacity) {
        WorldSaveLayout layout;
        if (auto s = layout.read(in); !s) return s;
        const auto& current = scenes.currentLevel();
        if (layout.matches(current, world))
            return decode(in, runtime, scenes, world, bindings, catalog, capacity, layout, current, ~0u);
        if constexpr (requires { scenes.worldLevels(); scenes.finishWorldLevel(runtime, false);
                                 scenes.stageWorldLevel(runtime, 0u, std::span<const Handle>{}); }) {
            const auto levels = scenes.worldLevels();
            unsigned target = ~0u;
            for (unsigned i = 0; i < levels.size(); ++i) {
                const auto& level = levels[i];
                if (!level.name) continue;
                auto* candidate = decltype(world){};
                for (const auto& item : catalog)
                    if (item.scene && !std::strcmp(level.name, item.scene)) {
                        if (candidate) return fail("Ambiguous world catalog");
                        candidate = &item;
                    }
                if (!layout.matches(level, candidate)) continue;
                if (target != ~0u) return fail("Ambiguous saved scene");
                target = i;
                world = candidate;
            }
            if (target != ~0u) {
                std::remove_cvref_t<decltype(bindings)> staged;
                if (world)
                    if (auto s = staged.bind(*world, levels[target]); !s) return s;
                return decode(in, runtime, scenes, world, staged, catalog, capacity, layout, levels[target], target);
            }
        }
        return fail("Missing scene or incompatible saved world layout");
    }
private:
    Status decode(FixedReader& in, RuntimeType& runtime, auto& scenes, const auto* world, const auto& bindings, auto catalog,
                  unsigned capacity, const WorldSaveLayout& layout, const auto& level, unsigned target) {
        const unsigned count = layout.count;
        if (pending_ || count < level.count || count > in.remaining() / sizeof(Handle) ||
            count > (~0u - sizeof(Pending)) / (sizeof(Handle) + 1) ||
            (!GameLimits::dynamic && count > GameLimits::objects))
            return fail("Invalid world handle count");
        void* memory = sceneArena().allocate(unsigned(sizeof(Pending) + count * (sizeof(Handle) + 1)));
        if (!memory) return fail("Cannot stage world handles");
        pending_ = ::new (memory) Pending{};
        pending_->count = count;
        std::memset(pending_->streamed(), 0, count);
        if (world)
            for (unsigned i = 0; i < world->managed.size(); ++i) pending_->streamed()[bindings[i]] = 1;
#if !ALPHA_PS1
        std::unordered_set<Handle> unique;
#endif
        auto digest = fixed_detail::mix(layout.scene, layout.map);
        bool remapped{};
        for (unsigned i = 0; i < count; ++i) {
            unsigned slot = i;
            if (layout.tagged && i < level.count) {
                unsigned source{};
                if (!in.read(source)) return fail("Missing saved object ID");
                digest = fixed_detail::mix(digest, source);
                slot = WorldSaveLayout::resolve(level, i, source);
                remapped |= slot != i;
                if (slot >= level.count || (pending_->streamed()[slot] & 2u))
                    return fail("Unknown or duplicate saved object ID");
            }
            auto& id = pending_->ids()[slot];
            if (!in.read(id) || (id && !extension_.contains(id))) return fail("Invalid world object handle");
#if ALPHA_PS1
            if (id)
                for (unsigned j = 0; j < count; ++j)
                    if ((pending_->streamed()[j] & 2u) && id == pending_->ids()[j])
                        return fail("Duplicate world object handle");
#else
            if (id && !unique.insert(id).second) return fail("Duplicate world object handle");
#endif
            pending_->streamed()[slot] |= 2u;
            if (i < level.count) continue;
            bool stream{};
            if (!in.read(stream) || (stream && (!id || !world))) return fail("Invalid world actor");
            pending_->streamed()[i] |= stream;
        }
        if (layout.tagged && digest != layout.signature) return fail("Invalid saved ID sequence");
        auto limit = [&](unsigned id) -> unsigned {
            for (const auto& entry : catalog)
                if (&entry != world && entry.scene && worldKey(entry) == id) return entry.stateBudget;
            return 0;
        };
        if (auto s = pending_->history.read(in, limit, capacity); !s) return s;
        if (world)
            if (auto s = pending_->state.read(in, *world, bindings, level, capacity - pending_->history.bytes(),
                                              remapped); !s) return s;
        if (target != ~0u) {
            auto ids = std::span<const Handle>{pending_->ids(), count};
            if constexpr (requires { scenes.stageWorldLevel(runtime, target, ids); }) {
                pending_->level = target;
                return scenes.stageWorldLevel(runtime, target, ids);
            }
            return fail("Scene does not support level changes");
        }
        if (!scenes.reserveWorldHandles(count)) return fail("Cannot reserve saved handles");
        return {};
    }
public:
    void finish(bool commit, RuntimeType& runtime, auto& scenes, WorldState& state, WorldHistory& history) {
        if constexpr (requires { scenes.finishWorldLevel(runtime, commit); })
            if (changingLevel()) scenes.finishWorldLevel(runtime, commit);
        if (commit) {
            for (unsigned i = 0; i < pending_->count; ++i) {
                auto& id = pending_->ids()[i];
                if (id && (pending_->streamed()[i] & 1u)) {
                    (void)runtime.destroyObject(id);
                    id = {};
                }
            }
            scenes.bindWorldHandles(runtime, std::span<const Handle>{pending_->ids(), pending_->count});
            state.swap(pending_->state);
            history.swap(pending_->history);
        }
        discard();
    }
};
}
