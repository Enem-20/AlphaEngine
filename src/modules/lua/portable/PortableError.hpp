#pragma once
extern "C" {
#include <lua.h>
}

namespace Alpha::Engine::portable {
inline int error(lua_State* vm, const char* message) {
    lua_pushstring(vm, message);
    return lua_error(vm);
}
}
