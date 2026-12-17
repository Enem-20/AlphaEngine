#pragma once

#include <Alpha/Engine/GameLua.hpp>
#include <Alpha/Engine/GameScripts.hpp>
#include <Alpha/Engine/detail/SceneObjects.hpp>
#if !ALPHA_PS1
#include <algorithm>
#endif

namespace Alpha::Engine::detail {

class SceneBehaviours {
    static constexpr bool available = GameLua::available() && GameScripts::count;
#if ALPHA_PORTABLE_LUA
    struct Entry {
        GameLua lua;
        Entry* next{};
#if !ALPHA_PS1
        Entry* sibling{};
#endif
        const char* path{};
        unsigned owner{}, handle{};
        bool enabled{};
    };

    struct Empty {};
    using Storage = std::conditional_t<available && !GameLimits::dynamic, Entry[GameLimits::luaInstances], Empty>;
    [[no_unique_address]] Storage pool_;
    Entry* head_{};
    Entry** tail_{&head_};
    unsigned count_{}, last_{};
#if !ALPHA_PS1
    GameBuffer<Entry*, GameLimits::dynamic || !available ? 0 : GameLimits::luaInstances> owners_;
    unsigned groups_{};

    bool groupOwners() {
        if (groups_) return true;
        if (!owners_.ensure(count_)) return false;
        unsigned index = 0;
        for (auto* entry = head_; entry; entry = entry->next) owners_[index++] = entry;
        std::sort(owners_.data(), owners_.data() + count_, [](const Entry* a, const Entry* b) {
            return a->owner != b->owner ? a->owner < b->owner : a->handle < b->handle;
        });
        Entry* previous = nullptr;
        for (unsigned i = 0; i < count_; ++i) {
            auto* entry = owners_[i];
            entry->sibling = nullptr;
            if (previous && previous->owner == entry->owner) previous->sibling = entry;
            else owners_[groups_++] = entry;
            previous = entry;
        }
        return true;
    }
#endif

    static Entry* acquire(auto& pool) {
        if constexpr (!available) return nullptr;
#if !ALPHA_PS1
        else if constexpr (GameLimits::dynamic) return new (std::nothrow) Entry;
#endif
        else {
            for (auto& entry : pool) if (!entry.handle) return &entry;
            return nullptr;
        }
    }

    static void release(Entry* entry) {
#if !ALPHA_PS1
        if constexpr (GameLimits::dynamic) {
            delete entry;
            return;
        }
#endif
        entry->handle = 0;
    }

    Result<Entry*> attach(SceneObject& object, GameScripts::Script script, unsigned handle, bool enabled) {
        if (!handle || (handle & nativeHandleBit)) return fail("Behaviour handles exhausted");
        if (!script.source) return fail("Unknown Lua script");
        auto* entry = acquire(pool_);
        if (!entry) return fail("Lua instance capacity exceeded");
        PortableLua::Bindings bindings{&object, [](void* context, const char* name, const char* key,
                                                 double& number, bool write, bool* boolean) {
            return static_cast<SceneObject*>(context)->field(name, key, number, write, boolean);
        }, object.id(), [](void* context, const char* name, const char* key, const char*& text,
                           std::size_t& length, bool write) {
            double unused{};
            return static_cast<SceneObject*>(context)->field(name, key, unused, write, nullptr, &text, &length);
        }, [](void* context) { return static_cast<SceneObject*>(context)->getComponent<Material>(); }};
        const auto size = static_cast<unsigned>(std::strlen(script.source));
        if (auto status = entry->lua.start(script.source, size, object.transform(), &bindings); !status) {
            release(entry);
            return fail(status.error());
        }
        entry->owner = object.id();
        entry->path = script.name;
        entry->handle = handle;
        entry->enabled = enabled;
        entry->next = nullptr;
        *tail_ = entry;
        tail_ = &entry->next;
        ++count_;
#if !ALPHA_PS1
        groups_ = 0;
#endif
        return entry;
    }

    Status erase(unsigned id, unsigned handle) {
        Status result;
        auto** cursor = &head_;
        while (auto* entry = *cursor) {
            if ((id && id != entry->owner) || (handle && handle != entry->handle)) {
                cursor = &entry->next;
                continue;
            }
            auto status = entry->lua.close();
            if (result && !status) result = status;
            *cursor = entry->next;
            if (!*cursor) tail_ = cursor;
            release(entry);
            --count_;
#if !ALPHA_PS1
            groups_ = 0;
#endif
            if (handle) return result;
        }
        if (handle) return fail("Unknown behaviour");
        return result;
    }

    static Status run(Entry& entry, SceneObjects& objects, float dt) {
        auto* object = objects.findObject(entry.owner);
        if (!object) return fail("Missing Lua owner");
        auto& script = entry.lua.script_;
        const bool enabled = object->active() && entry.enabled;
        if (auto status = script.setEnabled(enabled); !status) return status;
        return enabled ? script.update(dt) : Status{};
    }

    Status records(GameReader& in, SceneObjects* objects, const SceneOwners* owners, unsigned count, unsigned last) {
        unsigned previous = 0;
        for (unsigned i = 0; i < count; ++i) {
            unsigned id{}, handle{}, length{};
            bool enabled{};
            if (!in.read(id, handle, enabled, length) || !id || handle <= previous || handle > last || !length ||
                (owners && !owners->contains(id)))
                return fail("Invalid behaviour record");
            previous = handle;
            auto name = in.readBytes(length);
            if (!name) return fail(name.error());
            const auto script = GameScripts::lookup(reinterpret_cast<const char*>(*name), length);
            if (!script.source) return fail("Saved Lua script unavailable");
            if (!objects) {
                if (auto status = PortableLua::verify(in); !status) return status;
                continue;
            }
            auto* object = objects->findObject(id);
            if (!object) return fail("Missing Lua owner");
            auto entry = attach(*object, script, handle, enabled);
            if (!entry) return fail(entry.error());
            if (auto status = (*entry)->lua.script_.read(in); !status) return status;
        }
        if (objects) last_ = last;
        return {};
    }
#endif

    Status decode(GameReader& in, [[maybe_unused]] SceneObjects* objects, [[maybe_unused]] const SceneOwners* owners) {
        unsigned count{}, last{};
        if (!in.read(count, last) || (last & nativeHandleBit) || count > last || (!GameLimits::dynamic && count > GameLimits::luaInstances))
            return fail("Invalid behaviour count");
#if ALPHA_PORTABLE_LUA
        if constexpr (available) return records(in, objects, owners, count, last);
#endif
        if (count) return fail("Lua is unavailable");
        return {};
    }

public:
    SceneBehaviours() = default;
    SceneBehaviours(const SceneBehaviours&) = delete;
    SceneBehaviours& operator=(const SceneBehaviours&) = delete;
    ~SceneBehaviours() { (void)close(); }

    BehaviourHost host() {
#if ALPHA_PORTABLE_LUA
        if constexpr (available) return {this,
            [](void* ctx, SceneObject& object, const char* type, const char* path) -> Result<unsigned> {
                if (!type || std::strcmp(type, "Lua")) return fail("Unknown behaviour type");
                auto& self = *static_cast<SceneBehaviours*>(ctx);
                auto entry = self.attach(object, GameScripts::lookup(path), self.last_ + 1, true);
                if (!entry) return fail(entry.error());
                return ++self.last_;
            },
            [](void* ctx, unsigned id, unsigned handle, bool enabled) -> Status {
                for (auto* entry = static_cast<SceneBehaviours*>(ctx)->head_; entry; entry = entry->next) {
                    if (entry->owner != id || entry->handle != handle) continue;
                    entry->enabled = enabled;
                    return {};
                }
                return fail("Unknown behaviour");
            },
            [](void* ctx, unsigned id, unsigned handle) -> Status {
                if (!handle) return fail("Unknown behaviour");
                return static_cast<SceneBehaviours*>(ctx)->erase(id, handle);
            },
            [](void* ctx, unsigned id) {
                return static_cast<SceneBehaviours*>(ctx)->erase(id, 0);
            }};
#endif
        return {};
    }

    [[nodiscard]] Status tick([[maybe_unused]] float dt, [[maybe_unused]] SceneObjects& objects) {
#if ALPHA_PORTABLE_LUA
        if constexpr (available) for (auto* entry = head_; entry; entry = entry->next) {
            if (auto status = run(*entry, objects, dt); !status) return status;
        }
#endif
        return {};
    }

    [[nodiscard]] Status tick(float dt, SceneObjects& objects, [[maybe_unused]] auto& jobs) {
#if ALPHA_PORTABLE_LUA && !ALPHA_PS1
        if constexpr (available) if (count_ > 1 && jobs.workerCount() > 1) {
            if (!groupOwners()) return fail("Cannot allocate Lua dispatch index");
            if (groups_ > 1) return jobs.parallelFor(groups_, [&](std::size_t index) -> Status {
                for (auto* entry = owners_[index]; entry; entry = entry->sibling)
                    if (auto status = run(*entry, objects, dt); !status) return status;
                return {};
            });
        }
#endif
        return tick(dt, objects);
    }

    [[nodiscard]] Status close() {
#if ALPHA_PORTABLE_LUA
        if constexpr (available) return erase(0, 0);
#endif
        return {};
    }

    [[nodiscard]] Status write(GameWriter& out) {
#if ALPHA_PORTABLE_LUA
        if constexpr (available) {
            if (auto status = out.write(count_, last_); !status) return status;
            for (auto* entry = head_; entry; entry = entry->next) {
                const auto length = static_cast<unsigned>(std::strlen(entry->path));
                if (auto status = out.write(entry->owner, entry->handle, entry->enabled, length); !status) return status;
                if (auto status = out.writeBytes(entry->path, length); !status) return status;
                if (auto status = entry->lua.script_.write(out); !status) return status;
            }
            return {};
        }
#endif
        return out.write(0u, 0u);
    }

    [[nodiscard]] Status verify(GameReader& in, const SceneOwners* owners = nullptr) {
        return decode(in, nullptr, owners);
    }
    [[nodiscard]] Status read(GameReader& in, SceneObjects& objects) {
#if ALPHA_PORTABLE_LUA
        if constexpr (available) if (head_) return fail("Existing Lua behaviours must be closed before restoration");
#endif
        auto result = decode(in, &objects, nullptr);
        if (!result) (void)close();
        return result;
    }
};

}
