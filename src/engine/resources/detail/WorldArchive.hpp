#pragma once
#include <Alpha/Engine/SaveExtension.hpp>
#include <Alpha/Engine/detail/WorldHistory.hpp>
#include <Alpha/Engine/detail/WorldState.hpp>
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
    static unsigned signature(const auto& level, const auto* world) {
        auto key = fixed_detail::hash(level.name);
        key = fixed_detail::mix(key, world ? worldKey(*world) : 0);
        for (unsigned i = 0; i < level.count; ++i)
            key = fixed_detail::mix(key, level.sourceIds ? level.sourceIds[i] : i);
        return key;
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
        if (!out.write(signature(level, world), count)) return fail("World save header");
        for (unsigned i = 0; i < count; ++i) {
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
    Status stage(FixedReader& in, auto& scenes, const auto* world, const auto& bindings, auto catalog) {
        const auto& level = scenes.currentLevel();
        unsigned key{}, count{};
        if (!in.read(key, count) || key != signature(level, world))
            return fail("Load this save in its original scene with the matching world layout");
        if (pending_ || count < level.count || count > in.remaining() / sizeof(Handle) ||
            count > (~0u - sizeof(Pending)) / (sizeof(Handle) + 1) || !scenes.reserveWorldHandles(count))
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
        for (unsigned i = 0; i < count; ++i) {
            auto& id = pending_->ids()[i];
            if (!in.read(id) || (id && !extension_.contains(id))) return fail("Invalid world object handle");
#if ALPHA_PS1
            if (id)
                for (unsigned j = 0; j < i; ++j)
                    if (id == pending_->ids()[j]) return fail("Duplicate world object handle");
#else
            if (id && !unique.insert(id).second) return fail("Duplicate world object handle");
#endif
            if (i < level.count) continue;
            bool stream{};
            if (!in.read(stream) || (stream && (!id || !world))) return fail("Invalid world actor");
            pending_->streamed()[i] = stream;
        }
        auto limit = [&](unsigned id) -> unsigned {
            for (const auto& entry : catalog)
                if (&entry != world && entry.scene && worldKey(entry) == id) return entry.stateBudget;
            return 0;
        };
        if (auto s = pending_->history.read(in, limit); !s) return s;
        if (world) return pending_->state.read(in, *world, bindings, level);
        return {};
    }
    void finish(bool commit, RuntimeType& runtime, auto& scenes, WorldState& state, WorldHistory& history) {
        if (commit) {
            for (unsigned i = 0; i < pending_->count; ++i) {
                auto& id = pending_->ids()[i];
                if (id && pending_->streamed()[i]) {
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
