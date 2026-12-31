#include <Alpha/Engine/Module.hpp>
#include "Bindings.hpp"
#include "Lifecycle.hpp"
#include "PersistentState.hpp"
#include "VmPool.hpp"
#include "Source.hpp"
#if defined(ALPHA_DOCUMENT_FORMATS) && ALPHA_DOCUMENT_FORMATS
#include "DocumentState.hpp"
#endif

extern "C" {
#include <luajit.h>
#include <lauxlib.h>
#include <lualib.h>
}

#include <charconv>
#include <cstring>
#include <memory>
#include <new>
#include <string>

using namespace Alpha::Engine;

namespace {

extern const Behaviour lua;

int invoke(lua_State* vm);

struct Load {
    LuaBindings::Machine& machine;
    const char* path;
    const std::string& code;
    std::string_view saved;
    int env = LUA_NOREF;
};

int initialize(lua_State* vm) {
    auto& load = *static_cast<Load*>(lua_touserdata(vm, 1));
    if (load.machine.invokeRef == LUA_NOREF) {
        lua_pushcfunction(vm, invoke);
        load.machine.invokeRef = luaL_ref(vm, LUA_REGISTRYINDEX);
    }
    auto& context = load.machine.context;
    const auto& object = *context.object;
    lua_newtable(vm);
    lua_pushinteger(vm, static_cast<lua_Integer>(object.id));
    lua_setfield(vm, -2, "id");
    lua_pushstring(vm, object.name);
    lua_setfield(vm, -2, "name");
    LuaBindings::install(vm, context, context.transform);
    if (load.saved.empty()) lua_newtable(vm);
    else LuaData::decode(vm, load.saved);
    lua_setfield(vm, -2, "state");
    load.machine.pushEnvironment();
    const int env = lua_gettop(vm);
    lua_pushfstring(vm, "@%s", load.path);
    if (luaL_loadbufferx(vm, load.code.data(), load.code.size(), lua_tostring(vm, -1), "t"))
        return lua_error(vm);
    lua_pushvalue(vm, env);
    lua_setfenv(vm, -2);
    lua_call(vm, 0, 0);
    lua_settop(vm, env);
    bool defined = false;
    lua_pushnil(vm);
    while (lua_next(vm, env)) {
        if (lua_type(vm, -2) == LUA_TSTRING) {
            std::string_view key(lua_tostring(vm, -2));
            defined |= key != "self" && key != "_G";
        }
        lua_pop(vm, 1);
    }
    if (!defined) return luaL_error(vm, "expected a lifecycle hook or public Lua component member");
    LuaLifecycle::bindLifecycle(vm, [&](const char* name) {
        lua_pushstring(vm, name);
        lua_rawget(vm, env);
    }, [&](int) { lua_pop(vm, 1); });
    load.env = luaL_ref(vm, LUA_REGISTRYINDEX);
    return 0;
}

struct Call {
    int environment;
    Event event;
    float dt;
    LuaBindings::Context& bindings;
};

int invoke(lua_State* vm) {
    const auto& call = *static_cast<Call*>(lua_touserdata(vm, 1));
    LuaBindings::refresh(vm, call.bindings);
    lua_rawgeti(vm, LUA_REGISTRYINDEX, call.environment);
    lua_pushstring(vm, LuaLifecycle::names[static_cast<unsigned>(call.event)]);
    lua_rawget(vm, -2);
    if (lua_isnil(vm, -1)) return 0;
    lua_call(vm, LuaLifecycle::arguments(vm, call.event, call.dt), 0);
    return 0;
}

struct Script {
    LuaBindings::VmPool& pool;
    LuaBindings::Source file;
    std::shared_ptr<LuaBindings::Machine> machine;
    int active = LUA_NOREF;
    int slot = LUA_NOREF;
    bool missing{}, faulted{}, preparing{}, updated{};
    std::uint64_t id{};

    Script(LuaBindings::VmPool& pool, const char* asset) : pool(pool), file(pool.services().source, asset) {}

    ~Script() {
        if (!machine) return;
        publish(LUA_NOREF);
        luaL_unref(machine->state, LUA_REGISTRYINDEX, slot);
    }

    void log(const char* message) const noexcept {
        char buffer[1024];
        auto* object = machine ? machine->context.object : nullptr;
        char number[20];
        auto end = std::to_chars(number, number + sizeof(number), id).ptr;
        const std::string_view parts[] = {
            "Lua [", file.path(), ", ", object ? object->name : "object", " #", {number, end}, "] ", message
        };
        std::size_t used = 0;
        for (auto part : parts) {
            auto clipped = part.substr(0, sizeof(buffer) - used - 1);
            std::memcpy(buffer + used, clipped.data(), clipped.size());
            used += clipped.size();
        }
        buffer[used] = '\0';
        pool.services().report(buffer);
    }

    bool bind(Object& object) {
        if (machine) return true;
        id = object.id;
        machine = pool.acquire(object.groupIndex);
        if (!machine) log("could not acquire LuaJIT state");
        return bool(machine);
    }

    bool run(lua_CFunction fn, void* arg) const noexcept {
        auto* vm = machine->state;
        int status;
        if (fn == invoke) {
            lua_rawgeti(vm, LUA_REGISTRYINDEX, machine->invokeRef);
            lua_pushlightuserdata(vm, arg);
            status = lua_pcall(vm, 1, 0, 0);
        } else status = lua_cpcall(vm, fn, arg);
        if (status == 0) return true;
        log(lua_type(vm, -1) == LUA_TSTRING ? lua_tostring(vm, -1) : "non-string Lua error");
        lua_pop(vm, 1);
        return false;
    }

    bool emit(int env, Event event, float dt = 0) noexcept {
        Call call{env, event, dt, machine->context};
        return run(invoke, &call);
    }

    void finish(bool success) noexcept {
        const auto& view = machine->context.view;
        if (view.finish) view.finish(view.context, success);
    }

    std::shared_ptr<const std::string> readSource(bool restore = false) noexcept {
        auto text = file.read(restore);
        if (!text) {
            if (!missing) log(text.error());
            missing = true;
            return {};
        }
        missing = false;
        return std::move(*text);
    }

    int prepare(const std::string& source, std::string_view saved = {}) noexcept {
        Load load{*machine, file.path(), source, saved};
        preparing = true;
        const bool ready = run(initialize, &load);
        preparing = false;
        return ready ? load.env : LUA_NOREF;
    }

    void expose(int env) {
        auto* vm = machine->state;
        if (slot != LUA_NOREF) {
            lua_rawgeti(vm, LUA_REGISTRYINDEX, slot);
            if (env == LUA_NOREF) lua_pushboolean(vm, 0);
            else lua_rawgeti(vm, LUA_REGISTRYINDEX, env);
            lua_rawseti(vm, -2, 1);
            lua_pop(vm, 1);
        }
    }

    void publish(int env) {
        expose(env);
        if (active != env) luaL_unref(machine->state, LUA_REGISTRYINDEX, active);
        active = env;
    }

    bool pushProxy(lua_State* vm) {
        if (active == LUA_NOREF && !preparing && !machine->context.restoring) {
            auto code = readSource();
            if (!code) return false;
            auto env = prepare(*code);
            if (env == LUA_NOREF) return false;
            publish(env);
            pool.pinLoaded(file, code);
        }
        if (slot == LUA_NOREF) {
            machine->pushSlot();
            slot = luaL_ref(machine->state, LUA_REGISTRYINDEX);
            expose(active);
        }
        lua_rawgeti(vm, LUA_REGISTRYINDEX, slot);
        lua_rawgeti(vm, -1, 2);
        lua_remove(vm, -2);
        return true;
    }

    bool snapshot(WriteBytes write, void* context) const noexcept {
        if (active == LUA_NOREF) {
            log("cannot save a script without an active environment");
            return false;
        }
        LuaData::Sink sink{write, context, active};
        return write && run(LuaData::encode, &sink);
    }

    bool snapshot(std::string& saved) const noexcept {
        auto append = [](void* output, const char* data, std::size_t size) noexcept {
            auto& target = *static_cast<std::string*>(output);
            if (size > target.max_size() - target.size()) return false;
            target.append(data, size);
            return true;
        };
        return snapshot(append, &saved);
    }

    bool stage(Object& object, const std::string& source, Event event, float dt) noexcept {
        std::string saved;
        if (active != LUA_NOREF && !snapshot(saved)) return false;
        auto& transform = machine->context.transform;
        transform = *object.transform;
        const int candidate = prepare(source, saved);
        if (candidate == LUA_NOREF) return false;
        const int previous = active;
        active = candidate;
        expose(active);
        if (!emit(candidate, Event::Awake) ||
            (event == Event::Update && (!emit(candidate, Event::OnEnable) ||
             !emit(candidate, Event::Start) || !emit(candidate, event, dt)))) {
            publish(previous);
            return false;
        }
        *object.transform = transform;
        return true;
    }

    bool reload(Object& object, Event event, float dt) noexcept {
        auto source = readSource();
        const int previous = active;
        if (!source || !stage(object, *source, event, dt)) return false;
        pool.pinLoaded(file, source);
        finish(true);
        if (previous != LUA_NOREF) {
            emit(previous, Event::OnDisable);
            emit(previous, Event::OnDestroy);
            luaL_unref(machine->state, LUA_REGISTRYINDEX, previous);
        }
        faulted = false;
        return true;
    }

    void dispatch(Object& object, Event event, float dt) noexcept {
        if (updated) {
            updated = false;
            if (event == Event::Update) return;
        }
        if (event == Event::Awake || event == Event::Update) {
            if (reload(object, event, dt)) return;
            finish(false);
        }
        if (active == LUA_NOREF || (faulted && event != Event::OnDisable && event != Event::OnDestroy))
            return;
        auto& transform = machine->context.transform;
        transform = *object.transform;
        if (emit(active, event, dt)) {
            *object.transform = transform;
            finish(true);
        } else faulted = true;
    }
};

void* create(const Host* host, const char* path) noexcept {
    auto* pool = LuaBindings::findPool(host);
    if (!pool || !path || !*path) return nullptr;
    return new (std::nothrow) Script(*pool, path);
}

void destroy(void* script) noexcept { delete static_cast<Script*>(script); }

struct Callback {
    Script& script;
    Callback(Script& script, Object& object, bool restoring = false) : script(script) {
        auto& context = script.machine->context;
        context.object = &object;
        context.view = object.native;
        context.restoring = restoring;
    }
    ~Callback() {
        script.finish(false);
        auto& context = script.machine->context;
        context.object = nullptr;
        context.view = {};
        context.restoring = false;
    }
};

// A preview can fail after some instances have already run their candidate
// Update. Keep their old environments alive, including the peer proxy slots.
struct SourceEdit {
    LuaBindings::VmPool& pool;
    std::string path;
    std::shared_ptr<const std::string> source;
    struct Previous {
        Script* script;
        int environment;
    };
    std::vector<Previous> previous;

    ~SourceEdit() {
        for (auto& [script, env] : previous) script->publish(env);
    }

    bool checkSyntax() const {
        std::unique_ptr<lua_State, decltype(&lua_close)> vm(luaL_newstate(), lua_close);
        if (!vm) return false;
        if (!luaL_loadbufferx(vm.get(), source->data(), source->size(), path.c_str(), "t")) return true;
        const auto* error = lua_tostring(vm.get(), -1);
        pool.services().report(error ? error : "Invalid Lua script");
        return false;
    }

    bool prepare(std::span<ScriptReloadProvider::Target> targets, float dt) {
        if (targets.empty()) return checkSyntax();
        previous.reserve(targets.size());
        for (auto& [instance, object] : targets) {
            auto& script = *static_cast<Script*>(instance);
            if (!script.bind(object)) return false;
            Callback callback(script, object);
            const int old = script.active;
            if (!script.stage(object, *source, Event::Update, dt)) return false;
            previous.push_back({&script, old});
        }
        return true;
    }

    void commit() {
        pool.publish(path, std::move(source));
        for (auto& [script, env] : previous) {
            luaL_unref(script->machine->state, LUA_REGISTRYINDEX, env);
            script->file.acceptPreview();
            script->missing = script->faulted = false;
            script->updated = true;
        }
        previous.clear();
    }
};

void* stageSource(void* context, const char* path, std::string_view source,
                  std::span<ScriptReloadProvider::Target> targets, float dt) noexcept {
    if (source.empty() || source.size() > 16 * 1024 * 1024) return nullptr;
    std::unique_ptr<SourceEdit> edit(new (std::nothrow) SourceEdit{
        *static_cast<LuaBindings::VmPool*>(context), path, std::make_shared<const std::string>(source), {}});
    if (!edit || !edit->prepare(targets, dt)) return nullptr;
    return edit.release();
}

void finishSource(void* transaction, bool commit) noexcept {
    std::unique_ptr<SourceEdit> edit(static_cast<SourceEdit*>(transaction));
    if (commit) edit->commit();
}

void clearSources(void* context, bool pin) noexcept {
    static_cast<LuaBindings::VmPool*>(context)->clearPreviews(pin);
}

void onEvent(void* script, Object* object, Event event, float dt) noexcept {
    auto& instance = *static_cast<Script*>(script);
    if (!instance.bind(*object)) return;
    Callback callback(instance, *object);
    instance.dispatch(*object, event, dt);
}

bool save(void* script, WriteBytes write, void* context) noexcept {
    return static_cast<Script*>(script)->snapshot(write, context);
}

bool load(void* script, Object* object, const char* bytes, std::size_t size) noexcept {
    auto& instance = *static_cast<Script*>(script);
    if (!bytes || !size || size > LuaData::maxBytes || !instance.bind(*object)) return false;
    const auto source = instance.readSource(true);
    if (!source) return false;
    Callback callback(instance, *object, true);
    instance.machine->context.transform = *object->transform;
    const auto env = instance.prepare(*source, {bytes, size});
    if (env == LUA_NOREF) return false;
    instance.publish(env);
    instance.pool.pinLoaded(instance.file, source);
    return true;
}

#if defined(ALPHA_DOCUMENT_FORMATS) && ALPHA_DOCUMENT_FORMATS
bool saveDocument(void* script, WriteBytes write, void* context) noexcept {
    auto& instance = *static_cast<Script*>(script);
    std::string saved;
    if (!write || !instance.snapshot(saved)) return false;
    const auto text = LuaData::toDocument(saved);
    if (!text) {
        instance.log(text.error().c_str());
        return false;
    }
    return write(context, text->data(), text->size());
}

bool loadDocument(void* script, Object* object, const char* bytes, std::size_t size) noexcept {
    if (!bytes) return false;
    const auto saved = LuaData::fromDocument({bytes, size});
    if (!saved) {
        static_cast<Script*>(script)->log(saved.error().c_str());
        return false;
    }
    return load(script, object, saved->data(), saved->size());
}
#endif

const Behaviour lua{"Lua", create, destroy, onEvent, save, load,
#if defined(ALPHA_DOCUMENT_FORMATS) && ALPHA_DOCUMENT_FORMATS
                    saveDocument, loadDocument,
#endif
};
}

ALPHA_MODULE const Module* alphaModule() noexcept {
    static constexpr ScriptProvider language{"Lua", LuaBindings::dispatchComponent};
    static constexpr ScriptReloadProvider reload{stageSource, finishSource, clearSources};
    static const Module api{.name = "AlphaLua", .create = LuaBindings::createPool,
                            .destroy = LuaBindings::destroyPool, .behaviours = &lua,
                            .behaviourCount = 1, .services = exportServices<language, reload>,
                            .scheduling = ObjectScheduling::Grouped};
    return &api;
}


LuaBindings::Lookup Alpha::Engine::LuaBindings::pushScript(lua_State* vm, Context& context, const char* name) {
    auto* object = context.object;
    if (!object || !object->findBehaviour) return Lookup::Missing;
    auto* peer = static_cast<::Script*>(object->findBehaviour(object->context, &lua, name));
    if (!peer) return Lookup::Missing;
    if (!peer->bind(*object) || &peer->machine->context != &context || !peer->pushProxy(vm))
        return Lookup::Unavailable;
    return Lookup::Ready;
}
