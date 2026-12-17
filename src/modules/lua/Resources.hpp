#pragma once

#include <Alpha/Contracts/Host.hpp>

struct lua_State;

namespace Alpha::Engine {
struct LuaAssets {
    void* context;
    LoadAsset loadAsset;
    AssetEpoch assetEpoch;
    decltype(Host::assetSchema) assetSchema;
};
namespace LuaBindings { struct Context; }

namespace LuaResources {
void install(lua_State* vm, const LuaAssets& host, LuaBindings::Context& context);
}
}
