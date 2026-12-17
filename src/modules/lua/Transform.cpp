#include "Bindings.hpp"
#include <Alpha/Engine/detail/LuaFields.hpp>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include <cmath>
#include <limits>
#include <new>
#include <string_view>

namespace Alpha::Engine::LuaBindings {
namespace {

constexpr auto vectorType = "AlphaEngine.Vec3";
struct VectorRef { Vec3* value; };

Vec3& vector(lua_State* vm, int index) {
    return *static_cast<VectorRef*>(luaL_checkudata(vm, index, vectorType))->value;
}

float number(lua_State* vm, int index) {
    const auto value = luaL_checknumber(vm, index);
    if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
        luaL_error(vm, "expected a finite coordinate in float range");
    return static_cast<float>(value);
}

using detail::lua::axes;
using detail::lua::vectors;
using detail::lua::setterNames;

int coordinates(lua_State* vm, const Vec3& v) {
    for (auto axis : axes) lua_pushnumber(vm, v.*axis.member);
    return static_cast<int>(axes.size());
}

float* axis(lua_State* vm) {
    auto& v = vector(vm, 1);
    std::size_t size{};
    const char* key = lua_tolstring(vm, 2, &size);
    if (!key) return nullptr;
    for (auto axis : axes)
        if (std::string_view(key, size) == axis.name) return &(v.*axis.member);
    return nullptr;
}

Vec3 readVector(lua_State* vm, int first) {
    Vec3 result;
    for (auto axis : axes) result.*axis.member = number(vm, first++);
    return result;
}

void bindVector(lua_State* vm, int self, Vec3& value, const char* name, const char* setter) {
    new (lua_newuserdata(vm, sizeof(VectorRef))) VectorRef{&value};
    if (luaL_newmetatable(vm, vectorType)) {
        lua_pushcfunction(vm, [](lua_State* state) {
            auto* coordinate = axis(state);
            if (!coordinate) return 0;
            lua_pushnumber(state, *coordinate);
            return 1;
        });
        lua_setfield(vm, -2, "__index");
        lua_pushcfunction(vm, [](lua_State* state) {
            auto* coordinate = axis(state);
            if (!coordinate) return luaL_error(state, "expected x, y or z");
            *coordinate = number(state, 3);
            return 0;
        });
        lua_setfield(vm, -2, "__newindex");
        lua_pushcfunction(vm, [](lua_State* state) { return coordinates(state, vector(state, 1)); });
        lua_setfield(vm, -2, "__call");
        lua_pushliteral(vm, "Vec3");
        lua_setfield(vm, -2, "__metatable");
    }
    lua_setmetatable(vm, -2);
    lua_pushvalue(vm, -1);
    lua_pushcclosure(vm, [](lua_State* state) {
        return coordinates(state, vector(state, lua_upvalueindex(1)));
    }, 1);
    lua_setfield(vm, self, name);
    lua_pushvalue(vm, -1);
    lua_setfield(vm, -3, name);
    lua_pushcclosure(vm, [](lua_State* state) {
        vector(state, lua_upvalueindex(1)) = readVector(state, 1);
        return 0;
    }, 1);
    lua_pushvalue(vm, -1);
    lua_setfield(vm, self, setter);
    lua_setfield(vm, -2, setter);
}

int assignVector(lua_State* vm) {
    lua_pushvalue(vm, 2);
    lua_rawget(vm, lua_upvalueindex(1));
    if (!lua_isuserdata(vm, -1)) return luaL_error(vm, "unknown or read-only Transform field");
    auto& target = vector(vm, -1);
    if (lua_istable(vm, 3)) {
        for (auto axis : axes) lua_getfield(vm, 3, axis.name.data());
        target = readVector(vm, -static_cast<int>(axes.size()));
    } else {
        target = vector(vm, 3);
    }
    return 0;
}

}

void pushTransform(lua_State* vm, Transform& value) {
    const int self = lua_gettop(vm);
    lua_newuserdata(vm, 0);
    lua_createtable(vm, 0, 3);
    lua_createtable(vm, 0, 2 * vectors.size());
    for (std::size_t i = 0; i < vectors.size(); ++i)
        bindVector(vm, self, value.*vectors[i].member, vectors[i].name.data(), setterNames[i].data());
    lua_pushvalue(vm, -1);
    lua_setfield(vm, -3, "__index");
    lua_pushcclosure(vm, assignVector, 1);
    lua_setfield(vm, -2, "__newindex");
    lua_pushliteral(vm, "Transform");
    lua_setfield(vm, -2, "__metatable");
    lua_setmetatable(vm, -2);
}

}
