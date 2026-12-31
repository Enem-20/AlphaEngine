#pragma once

#include <Alpha/Engine/GameLua.hpp>
#include <Alpha/Engine/GameScripts.hpp>
#include <Alpha/Engine/detail/SceneObjects.hpp>
#if !ALPHA_PS1
#include <algorithm>
#if defined(ALPHA_LIVE_LUA_DIR)
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#endif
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
#if defined(ALPHA_LIVE_LUA_DIR)
        std::filesystem::file_time_type stamp{};
#endif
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

    static Status start(Entry& entry, SceneObject& object, const char* source, unsigned size) {
        PortableLua::Bindings bindings{&object, [](void* context, const char* name, const char* key,
                                                 double& number, bool write, bool* boolean) {
            return static_cast<SceneObject*>(context)->field(name, key, number, write, boolean);
        }, object.id(), [](void* context, const char* name, const char* key, const char*& text,
                           std::size_t& length, bool write) {
            double unused{};
            return static_cast<SceneObject*>(context)->field(name, key, unused, write, nullptr, &text, &length);
        }, [](void* context) { return static_cast<SceneObject*>(context)->getComponent<Material>(); }};
#if ALPHA_PS1
        return entry.lua.start(source, size, object.transform(), &bindings);
#else
        return entry.lua.start(source, size, object.transform(), &bindings, {GameScripts::sourcePrefix, entry.path});
#endif
    }

#if defined(ALPHA_LIVE_LUA_DIR)
    using Clock = std::chrono::steady_clock;
    Clock::time_point nextPoll_{};

    static Result<std::string> readSource(const std::filesystem::path& path) {
        Alpha::IO::InputFile stream(path, Alpha::IO::binary | Alpha::IO::ate);
        auto size = stream.tellg();
        if (size <= 0 || size > 16 * 1024 * 1024) return fail("Invalid Lua source size");
        std::string source(static_cast<std::size_t>(size), '\0');
        if (!stream.seekg(0).read(source.data(), size)) return fail("Cannot read Lua source");
        return source;
    }

    Status replace(Entry*& slot, SceneObject& object, const std::string& source) {
        auto* old = slot;
        std::unique_ptr<Entry> next(new (std::nothrow) Entry);
        std::unique_ptr<unsigned char[]> state(new (std::nothrow) unsigned char[GameLua::capacity()]);
        if (!next || !state) return fail("Cannot allocate Lua replacement");
        FixedWriter snapshot(state.get(), GameLua::capacity(), 0);
        if (auto status = old->lua.script_.write(snapshot); !status) return status;
        auto size = snapshot.finish();
        if (!size) return fail(size.error());
        const auto transform = object.transform();
        next->path = old->path;
        if (auto status = start(*next, object, source.data(), unsigned(source.size())); !status) return status;
        FixedReader reader(state.get(), *size, 0);
        if (auto status = next->lua.script_.read(reader); !status) {
            object.transform() = transform;
            return status;
        }
        next->next = old->next;
        next->owner = old->owner;
        next->stamp = old->stamp;
        next->handle = old->handle;
        next->enabled = old->enabled;
        slot = next.release();
        if (!slot->next) tail_ = &slot->next;
        groups_ = 0;
        delete old;
        return {};
    }

    void poll(SceneObjects& objects) {
        if (!head_) return;
        const auto now = Clock::now();
        if (now < nextPoll_) return;
        nextPoll_ = now + std::chrono::milliseconds(250);
        for (auto** cursor = &head_; *cursor; cursor = &(*cursor)->next) {
            auto& entry = **cursor;
            auto path = std::filesystem::path(ALPHA_LIVE_LUA_DIR) / entry.path;
            std::error_code error;
            const auto stamp = std::filesystem::last_write_time(path, error);
            if (error || stamp == entry.stamp) continue;
            auto* object = objects.findObject(entry.owner);
            if (!object) continue;
            auto source = readSource(path);
            if (!source) continue;
            entry.stamp = stamp;
            if (auto result = replace(*cursor, *object, *source); !result)
                std::fprintf(stderr, "%s - %s\n", entry.path, result.error().c_str());
        }
    }
#endif

    static Status open(Entry& entry, SceneObject& object, GameScripts::Script script) {
#if defined(ALPHA_LIVE_LUA_DIR)
        if constexpr (GameLimits::dynamic) {
            auto path = std::filesystem::path(ALPHA_LIVE_LUA_DIR) / script.name;
            std::error_code error;
            entry.stamp = std::filesystem::last_write_time(path, error);
            if (!error) {
                auto source = readSource(path);
                if (!source) return fail(source.error());
                return start(entry, object, source->data(), unsigned(source->size()));
            }
        }
#endif
        return start(entry, object, script.source, unsigned(std::strlen(script.source)));
    }

    Result<Entry*> attach(SceneObject& object, GameScripts::Script script, unsigned handle, bool enabled) {
        if (!handle || (handle & nativeHandleBit)) return fail("Behaviour handles exhausted");
        if (!script.source) return fail("Unknown Lua script");
        auto* entry = acquire(pool_);
        if (!entry) return fail("Lua instance capacity exceeded");
        entry->path = script.name;
        if (auto status = open(*entry, object, script); !status) {
            release(entry);
            return fail(status.error());
        }
        entry->owner = object.id();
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

#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
    Status captureRegion(unsigned id, GameWriter& out) {
        for (auto* e = head_; e; e = e->next) {
            if (e->owner != id) continue;
            const auto length = unsigned(std::strlen(e->path));
            auto& script = e->lua.script_;
            // Fresh defaults must be stable across VMs. The state table may
            // contain the current handle or have a different iteration order.
            if (!out.write(e->enabled, script.awake(), length) || !out.writeBytes(e->path, length))
                return fail("Cannot write world Lua binding");
            if (script.awake())
                if (auto status = script.write(out); !status) return status;
        }
        return {};
    }

    Status restoreRegion(SceneObject& object, unsigned count, GameReader& in) {
        for (unsigned i = 0; i < count; ++i) {
            unsigned length{};
            bool enabled{}, awake{};
            if (!in.read(enabled, awake, length) || !length) return fail("Invalid world Lua binding");
            auto path = in.readBytes(length);
            if (!path) return fail(path.error());
            auto source = GameScripts::lookup(reinterpret_cast<const char*>(*path), length);
            auto entry = attach(object, source, last_ + 1, enabled);
            if (!entry) return fail(entry.error());
            ++last_;
            if (awake)
                if (auto s = (*entry)->lua.script_.resumeRegion(in); !s) return s;
        }
        return {};
    }
#endif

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
            },
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
            [](void* ctx, unsigned id) {
                unsigned count{};
                for (auto* e = static_cast<SceneBehaviours*>(ctx)->head_; e; e = e->next)
                    count += e->owner == id;
                return count;
            },
            [](void* ctx, unsigned id, GameWriter& out) {
                return static_cast<SceneBehaviours*>(ctx)->captureRegion(id, out);
            },
            [](void* ctx, SceneObject& object, unsigned count, GameReader& in) {
                return static_cast<SceneBehaviours*>(ctx)->restoreRegion(object, count, in);
            }
#endif
        };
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
#if defined(ALPHA_LIVE_LUA_DIR)
        if constexpr (available && GameLimits::dynamic) poll(objects);
#endif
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
