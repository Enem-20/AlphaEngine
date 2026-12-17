#pragma once

#include <Alpha/Contracts/Event.hpp>
extern "C" {
#include <lua.h>
}

namespace Alpha::Engine::LuaLifecycle {
inline constexpr const char* names[]{"Awake", "OnEnable", "Start", "Update", "OnDisable", "OnDestroy"};
static_assert(sizeof(names) / sizeof(*names) == static_cast<unsigned>(Event::OnDestroy) + 1);

template<class Lookup, class Store>
int bindLifecycle(lua_State* vm, Lookup lookup, Store store) {
    int index = 1;
    for (auto name : names) {
        lookup(name);
        if (!lua_isnil(vm, -1) && !lua_isfunction(vm, -1)) {
            lua_pushfstring(vm, "%s must be a function", name);
            return lua_error(vm);
        }
        store(index++);
    }
    return 0;
}

inline int arguments(lua_State* vm, Event event, float dt) {
    if (event != Event::Update) return 0;
    lua_pushnumber(vm, dt);
    return 1;
}
}
