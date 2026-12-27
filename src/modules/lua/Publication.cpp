#include "NativeCatalog.hpp"
#include "NativeValues.hpp"
#include "Overloads.hpp"
#include <cstring>
#include <new>
#include <string_view>

namespace Alpha::Engine::LuaBindings {
namespace {
char revisionKey;

void openTable(lua_State* vm, int root, std::string_view path) {
    lua_pushvalue(vm, root);
    while (!path.empty()) {
        const auto dot = path.find('.');
        const auto part = path.substr(0, dot);
        lua_pushlstring(vm, part.data(), part.size());
        lua_rawget(vm, -2);
        if (lua_isnil(vm, -1)) {
            lua_pop(vm, 1);
            lua_newtable(vm);
            lua_pushlstring(vm, part.data(), part.size());
            lua_pushvalue(vm, -2);
            lua_rawset(vm, -4);
        } else if (!lua_istable(vm, -1)) luaL_error(vm, "conflicting C++ namespace");
        lua_remove(vm, -2);
        if (dot == path.npos) break;
        path.remove_prefix(dot + 1);
    }
}

const char* openParent(lua_State* vm, int root, const char* name) {
    const auto* dot = std::strrchr(name, '.');
    openTable(vm, root, {name, dot ? static_cast<std::size_t>(dot - name) : 0});
    return dot ? dot + 1 : name;
}

void addType(lua_State* vm, Context& context, bool engine, int root, const NativeType& type) {
    openTable(vm, root, type.name);
    bool constructor = false;
    for (std::size_t i = 0; i < type.functionCount; ++i) {
        const auto& f = type.functions[i];
        if (f.op == NativeOp::Constructor) constructor = true;
        if (operation(f.op) == NativeOp::Static) {
            pushCall(vm, context, engine, NativeOp::Static, type.name, f.name);
            lua_setfield(vm, -2, f.name);
        }
    }
    if (constructor) {
        pushCall(vm, context, engine, NativeOp::Constructor, type.name, "new");
        lua_setfield(vm, -2, "new");
        lua_newtable(vm);
        pushCall(vm, context, engine, NativeOp::Constructor, type.name, "new", 2);
        lua_setfield(vm, -2, "__call");
        lua_setmetatable(vm, -2);
    }
    lua_pop(vm, 1);
}

void publish(lua_State* vm, Context& context, bool engine) {
    const auto& view = context.view;
    lua_newtable(vm);
    const int root = lua_gettop(vm);
    const NativeCatalog modules{view, engine};
    for (std::size_t i = 0; i < modules.size(); ++i) {
        const auto& module = modules[i];
        for (std::size_t j = 0; j < module.typeCount; ++j) addType(vm, context, engine, root, module.types[j]);
        for (std::size_t j = 0; j < module.functionCount; ++j) {
            const auto& f = module.functions[j];
            const auto* field = openParent(vm, root, f.name);
            pushCall(vm, context, engine, NativeOp::Function, nullptr, f.name);
            lua_setfield(vm, -2, field);
            lua_pop(vm, 1);
        }
        for (std::size_t j = 0; j < module.constantCount; ++j) {
            const auto& constant = module.constants[j];
            const auto* field = openParent(vm, root, constant.name);
            if (!pushValue(vm, constant.value)) luaL_error(vm, "empty C++ constant '%s'", field);
            lua_setfield(vm, -2, field);
            lua_pop(vm, 1);
        }
    }
    if (engine) {
        lua_pushliteral(vm, "engine");
        lua_pushvalue(vm, root);
        lua_rawset(vm, LUA_GLOBALSINDEX);
        lua_pushliteral(vm, "Key");
        lua_getfield(vm, root, "Key");
        lua_rawset(vm, LUA_GLOBALSINDEX);
    }
    lua_pushstring(vm, engine ? "Engine" : "cpp");
    lua_insert(vm, -2);
    lua_rawset(vm, LUA_GLOBALSINDEX);
}

}

void refresh(lua_State* vm, Context& context) {
    const auto& view = context.view;
    lua_pushlightuserdata(vm, &revisionKey);
    lua_rawget(vm, LUA_REGISTRYINDEX);
    const bool current = lua_type(vm, -1) == LUA_TUSERDATA && lua_objlen(vm, -1) == sizeof(view.revision)
        && *static_cast<const std::uint64_t*>(lua_touserdata(vm, -1)) == view.revision;
    lua_pop(vm, 1);
    if (current) return;

    publish(vm, context, false);
    publish(vm, context, true);
    lua_pushlightuserdata(vm, &revisionKey);
    new (lua_newuserdata(vm, sizeof(std::uint64_t))) std::uint64_t(view.revision);
    lua_rawset(vm, LUA_REGISTRYINDEX);
}
}
