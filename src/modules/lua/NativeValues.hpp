#pragma once
#include "Bindings.hpp"
#include "Numbers.hpp"
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

namespace Alpha::Engine::LuaBindings {
inline NativeValue argument(lua_State* vm, int index) {
    NativeValue value;
    switch (lua_type(vm, index)) {
    case LUA_TBOOLEAN:
        value.kind = NativeKind::Boolean;
        value.boolean = lua_toboolean(vm, index) != 0;
        break;
    case LUA_TNUMBER: {
        const double n = lua_tonumber(vm, index);
        if (!std::isfinite(n)) return {};
        if (isInteger(n)) {
            value.kind = NativeKind::Integer;
            value.integer = static_cast<std::int64_t>(n);
        } else {
            value.kind = NativeKind::Number;
            value.number = n;
        }
        break;
    }
    case LUA_TSTRING:
        value.kind = NativeKind::String;
        value.text = lua_tolstring(vm, index, &value.length);
        break;
    default: return {};
    }
    return value;
}

inline int pushValue(lua_State* vm, const NativeValue& value) {
    switch (value.kind) {
    case NativeKind::Void: return 0;
    case NativeKind::Boolean: lua_pushboolean(vm, value.boolean); break;
    case NativeKind::Integer:
        if (!fitsInteger(value.integer))
            return luaL_error(vm, "C++ integer outside Lua's exact range");
        lua_pushnumber(vm, static_cast<lua_Number>(value.integer));
        break;
    case NativeKind::Number:
        if (!std::isfinite(value.number)) return luaL_error(vm, "non-finite C++ number");
        lua_pushnumber(vm, value.number);
        break;
    case NativeKind::String:
    case NativeKind::Error:
    case NativeKind::Failure:
        if (!value.text && value.length) return luaL_error(vm, "invalid C++ string");
        if (value.kind == NativeKind::Failure) lua_pushnil(vm);
        lua_pushlstring(vm, value.text ? value.text : "", value.length);
        if (value.kind == NativeKind::Error) return lua_error(vm);
        if (value.kind == NativeKind::Failure) return 2;
        break;
    default: return luaL_error(vm, "unsupported C++ value");
    }
    return 1;
}
}
