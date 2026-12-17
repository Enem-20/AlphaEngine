#pragma once

#include <Alpha/Engine/Module.hpp>
#include <mutex>

struct lua_State;

namespace Alpha::Engine::LuaBindings {

class Machine;
struct Context {
    std::recursive_mutex& nativeCalls;
    NativeView view{};
    Object* object{};
    Transform transform{};
    bool restoring{};
    Machine* machine{};
};

int pushValue(lua_State* vm, const NativeValue& value);
int pushMethod(lua_State* vm, const char* type, int (*callback)(lua_State*));
int invokeAsset(lua_State* vm, Context& context, const NativeType& type, const void* data, const char* name);

enum class Lookup { Missing, Unavailable, Ready };
Lookup pushScript(lua_State* vm, Context& context, const char* name);

void dispatchComponent(void*, Object&, const NativeType&, Event, float) noexcept;
void install(lua_State* vm, Context& context, Transform& transform);
void refresh(lua_State* vm, Context& context);

void pushTransform(lua_State* vm, Transform& value);

#if ALPHA_DOCUMENT_FORMATS
void pushSettingsFactory(lua_State* vm, const detail::SettingsService* service);
#endif

}
