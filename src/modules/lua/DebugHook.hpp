#pragma once

#include <string>

struct lua_State;
struct lua_Debug;

namespace Alpha::LuaDebug::DebugHook {
bool active();
void trace(lua_State* vm, lua_Debug* record);
void attach(lua_State* vm);
std::string portableChunk(const char* file, const char* directory, const char* source, unsigned size);
}
