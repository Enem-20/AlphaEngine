#include <Alpha/Engine/GameLua.hpp>
#include <cstdio>

extern "C" {
#include <lua.h>
}

// Only the test executable wraps lua_newstate. Inspect the VM that ran Update
// without exposing its handle or loading extra libraries in the game.
static lua_State* observed;
extern "C" lua_State* __real_lua_newstate(lua_Alloc, void*);
extern "C" lua_State* __wrap_lua_newstate(lua_Alloc allocator, void* context) {
    observed = __real_lua_newstate(allocator, context);
    return observed;
}

namespace {
using namespace Alpha::Engine;

int traceSize(lua_State* vm) {
    auto* bytes = static_cast<std::size_t*>(lua_touserdata(vm, 1));
    // luaopen_jit registers this loader. Opening jit here would enable it
    // in the probe itself and hide mistakes in the game's initialization.
    lua_getfield(vm, LUA_REGISTRYINDEX, "_PRELOAD");
    lua_getfield(vm, -1, "jit.util");
    lua_call(vm, 0, 1);
    lua_getfield(vm, -1, "tracemc");
    lua_pushinteger(vm, 1);
    lua_call(vm, 1, 1);
    if (lua_type(vm, -1) == LUA_TSTRING) *bytes = lua_objlen(vm, -1);
    return 0;
}

Status exercise() {
    static constexpr char source[] = R"(
        assert(jit == nil and ffi == nil and require == nil and package == nil)
        assert(io == nil and os == nil and debug == nil and loadstring == nil)
        function Update(dt)
            local sum = 0
            for i = 1, 65536 do sum = sum + dt end
            self.setPosition(sum, 0, 0)
        end
    )";
    Transform target{};
    GameLua script;
    if (auto status = script.openEmbedded<source>(target); !status) return status;
    if (auto status = script.update(.25f); !status) return status;
    if (target.position.x != 16384) return fail("Incorrect LuaJIT loop result");
    const auto used = script.used();
    std::size_t bytes{};
    if (!observed || lua_cpcall(observed, traceSize, &bytes) || !bytes)
        return fail("Update produced no LuaJIT machine code");
    std::printf("LuaJIT Update trace: %zu bytes, VM allocator: %u bytes\n", bytes, used);
    if (auto status = script.close(); !status) return status;

    static constexpr char navigation[] = "function Next(n, limit, step) return (n+step)%limit end";
    if (auto status = script.openEmbedded<navigation>(target); !status) return status;
    constexpr float args[]{0, 6, -1};
    for (unsigned i = 0; i < 10000; ++i) {
        auto next = script.invoke("Next", args, 3);
        if (!next) return fail(next.error());
        if (*next != 5) return fail("Wrong navigation result");
    }
    if (auto status = script.close(); !status) return status;

    // The same instance must enforce the budget after both a clean close
    // and a rejected trusted script, including failure before VM creation.
    auto checkSandbox = [&]() -> Status {
        target.position.x = 0;
        if (auto status = script.open(source, target); !status) return status;
        auto status = script.update(.25f);
        if (status || !status.error().contains("instruction limit") || target.position.x != 0)
            return fail("Sandbox failed to interrupt the loop");
        return script.close();
    };
    if (auto status = checkSandbox(); !status) return status;
    static constexpr char bytecode[] = "\x1bLJ";
    observed = nullptr;
    if (script.openEmbedded<bytecode>(target) || observed || script.active() || script.used())
        return fail("Embedded loader did not reject bytecode before VM creation");
    return checkSandbox();
}
}

int main() {
    if (auto status = exercise(); !status) {
        std::fprintf(stderr, "%s\n", status.error().c_str());
        return 1;
    }
    return 0;
}
