#include "VmPool.hpp"
#include "Environment.hpp"
#include <map>
#include <mutex>
#include "Resources.hpp"
#include "DebugHook.hpp"

extern "C" {
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

namespace Alpha::Engine::LuaBindings {
namespace {
char factoryKey;

struct Open {
    const LuaServices& host;
    Context& context;
};

int open(lua_State* vm) {
    luaL_openlibs(vm);
    const auto& [host, context] = *static_cast<Open*>(lua_touserdata(vm, 1));
    LuaResources::install(vm, host.assets, context);
    lua_pushlightuserdata(vm, &factoryKey);
    if (luaL_loadbufferx(vm, environmentCode, sizeof(environmentCode)-1, "@AlphaLua/Environment.lua", "t"))
        return lua_error(vm);
#if ALPHA_DOCUMENT_FORMATS
    pushSettingsFactory(vm, host.settingsService);
#else
    lua_pushnil(vm);
#endif
    lua_call(vm, 1, 1);
    lua_rawset(vm, LUA_REGISTRYINDEX);
    return 0;
}

void factory(lua_State* vm, int index) {
    lua_pushlightuserdata(vm, &factoryKey);
    lua_rawget(vm, LUA_REGISTRYINDEX);
    lua_rawgeti(vm, -1, index);
    lua_remove(vm, -2);
}
}

Machine::Machine(std::recursive_mutex& nativeCalls)
    : context{nativeCalls}, invokeRef(LUA_NOREF), state(luaL_newstate()) {}
Machine::~Machine() { if (state) lua_close(state); }

bool Machine::initialize(const LuaServices& host) {
    if (!state) return false;
    services_ = &host;
    context.machine = this;
    Open init{host, context};
    if (!lua_cpcall(state, open, &init)) {
        LuaDebug::DebugHook::attach(state);
        return true;
    }
    if (auto error = lua_tostring(state, -1)) host.report(error);
    return false;
}

Machine::Definition::Definition(const ResourceAccess& source, const char* path)
    : file(source, path), methods(LUA_NOREF), previous(LUA_NOREF) {}

void Machine::finishDefinition(const ComponentScript& script, bool success) {
    auto entry = definitions_.find(script.path);
    if (entry == definitions_.end()) return;
    auto& definition = entry->second;
    if (definition.previous == LUA_NOREF) return;
    if (!success) std::swap(definition.methods, definition.previous);
    luaL_unref(state, LUA_REGISTRYINDEX, definition.previous);
    definition.previous = LUA_NOREF;
}

bool Machine::pushComponentMember(const ComponentScript& script, const char* method) {
    auto entry = definitions_.find(script.path);
    if (entry == definitions_.end())
        entry = definitions_.try_emplace(script.path, services_->source, script.path).first;
    auto& definition = entry->second;
    if (auto source = definition.file.read(); source && *source) {
        factory(state, 3);
        lua_pushlstring(state, (*source)->data(), (*source)->size());
        lua_pushstring(state, script.path);
        lua_pushstring(state, script.schema);
        if (definition.methods == LUA_NOREF) lua_pushnil(state);
        else lua_rawgeti(state, LUA_REGISTRYINDEX, definition.methods);
        if (lua_pcall(state, 4, 1, 0) == 0) {
            luaL_unref(state, LUA_REGISTRYINDEX, definition.previous);
            definition.previous = definition.methods;
            definition.methods = luaL_ref(state, LUA_REGISTRYINDEX);
        } else {
            auto* reason = lua_tostring(state, -1);
            services_->report(reason ? reason : "Invalid Lua component");
            lua_pop(state, 1);
        }
    } else if (!source && definition.methods == LUA_NOREF) {
        services_->report(script.path);
    }
    if (definition.methods == LUA_NOREF) return false;
    lua_rawgeti(state, LUA_REGISTRYINDEX, definition.methods);
    lua_pushstring(state, method);
    lua_rawget(state, -2);
    lua_remove(state, -2);
    if (!lua_isnil(state, -1)) return true;
    lua_pop(state, 1);
    return false;
}

void Machine::pushEnvironment() const {
    factory(state, 1);
    lua_insert(state, -2);
    lua_call(state, 1, 1);
}

void Machine::pushSlot() const {
    factory(state, 2);
    lua_call(state, 0, 1);
}

VmPool::VmPool(LuaServices host) : host_(host), groups_(host.groups) {}

std::shared_ptr<Machine> VmPool::acquire(std::size_t group) {
    if (group >= groups_.size()) return {};
    auto& slot = groups_[group].scripts;
    if (auto live = slot.lock()) return live;
    auto created = std::make_shared<Machine>(nativeCalls_);
    if (!created->initialize(host_)) return {};
    slot = created;
    return created;
}

Machine* VmPool::componentMachine(std::size_t group) {
    if (group >= groups_.size()) return nullptr;
    auto& vm = groups_[group].components;
    if (!vm) vm = acquire(group);
    return vm.get();
}

namespace {
std::map<void*, VmPool> pools;
std::mutex registry;
}

void* createPool(const Host* host) noexcept {
    std::lock_guard lock(registry);
    auto [entry, added] = pools.try_emplace(host->context, *host);
    return added ? &entry->second : nullptr;
}

void destroyPool(void* pool) noexcept {
    std::lock_guard lock(registry);
    auto* owner = static_cast<VmPool*>(pool);
    pools.erase(owner->services().source.context);
}

VmPool* findPool(const Host* host) noexcept {
    std::lock_guard lock(registry);
    auto it = pools.find(host->context);
    return it != pools.end() ? &it->second : nullptr;
}
}
