#include "PortableLua.hpp"
#include "PortableError.hpp"
#include <Alpha/Engine/FixedArchive.hpp>

namespace Alpha::Engine {
namespace {
using portable::error;

bool readLifecycle(FixedReader& in, bool& awake, bool& enabled, bool& started) {
    return in.read(awake, enabled, started) && (awake || (!enabled && !started));
}

constexpr unsigned stateSchema = fixed_detail::hash("Alpha.LuaState.v1");
constexpr unsigned maxDepth = 8;
constexpr int stateStack = 4 * maxDepth + 12;
enum class Tag : unsigned char { End, False, True, Number, String, Table };

bool saveString(lua_State* vm, FixedWriter& out, int slot) {
    if (lua_type(vm, slot) != LUA_TSTRING) return false;
    std::size_t count;
    const auto* bytes = lua_tolstring(vm, slot, &count);
    if (count > 65535 || !out.write(static_cast<unsigned short>(count))) return false;
    return out.writeBytes(bytes, static_cast<unsigned>(count)).has_value();
}

bool saveTable(lua_State* vm, FixedWriter& out, int seen, unsigned depth) {
    if (depth == maxDepth) return false;
    const int table = lua_gettop(vm);
    lua_pushvalue(vm, table);
    lua_rawget(vm, seen);
    if (!lua_isnil(vm, -1)) return false;
    lua_pop(vm, 1);
    lua_pushvalue(vm, table);
    lua_pushboolean(vm, true);
    lua_rawset(vm, seen);
    lua_pushnil(vm);
    while (lua_next(vm, table)) {
        Tag tag;
        switch (lua_type(vm, -1)) {
        case LUA_TBOOLEAN: tag = lua_toboolean(vm, -1) ? Tag::True : Tag::False; break;
        case LUA_TNUMBER: tag = Tag::Number; break;
        case LUA_TSTRING: tag = Tag::String; break;
        case LUA_TTABLE: tag = Tag::Table; break;
        default: return false;
        }
        if (!out.write(tag) || !saveString(vm, out, -2)) return false;
        if (tag == Tag::Number) {
            const double n = lua_tonumber(vm, -1);
            if (!__builtin_isfinite(n) || !out.write(n)) return false;
        }
        if (tag == Tag::String && !saveString(vm, out, -1)) return false;
        if (tag == Tag::Table && !saveTable(vm, out, seen, depth + 1)) return false;
        lua_pop(vm, 1);
    }
    return out.write(Tag::End).has_value();
}

struct StateReader {
    FixedReader& in;
    bool complete;

    bool string(lua_State* vm) {
        unsigned short count;
        if (!in.read(count)) return false;
        auto bytes = in.readBytes(count);
        if (!bytes) return false;
        if (vm) lua_pushlstring(vm, reinterpret_cast<const char*>(*bytes), count);
        return true;
    }

    bool table(lua_State* vm, unsigned depth) {
        if (depth == maxDepth) return false;
        if (vm) lua_newtable(vm);
        const int index = vm ? lua_gettop(vm) : 0;
        Tag tag;
        while (in.read(tag)) {
            if (tag == Tag::End) return true;
            if (!string(vm)) return false;
            if (vm) {
                lua_pushvalue(vm, -1);
                lua_rawget(vm, index);
                if (!lua_isnil(vm, -1)) return false;
                lua_pop(vm, 1);
            }
            switch (tag) {
            case Tag::False: case Tag::True: if (vm) lua_pushboolean(vm, tag == Tag::True); break;
            case Tag::Number: {
                double n;
                if (!in.read(n) || !__builtin_isfinite(n)) return false;
                if (vm) lua_pushnumber(vm, n);
                break;
            }
            case Tag::String: if (!string(vm)) return false; break;
            case Tag::Table: if (!table(vm, depth + 1)) return false; break;
            default: return false;
            }
            if (vm) lua_rawset(vm, index);
        }
        return false;
    }
};

bool pushState(lua_State* vm) {
    if (!lua_checkstack(vm, stateStack)) return false;
    lua_getglobal(vm, "self");
    if (!lua_istable(vm, -1)) return false;
    lua_getfield(vm, -1, "state");
    return lua_istable(vm, -1);
}

bool reserveKeys(lua_State* vm, int dst, int src, bool undo) {
    if (!undo) {
        lua_pushvalue(vm, dst);
        lua_rawget(vm, 3);
        if (!lua_isnil(vm, -1)) return false;
        lua_pop(vm, 1);
        lua_pushvalue(vm, dst);
        lua_pushboolean(vm, true);
        lua_rawset(vm, 3);
    }
    lua_pushnil(vm);
    while (lua_next(vm, src)) {
        lua_pushvalue(vm, -2);
        lua_rawget(vm, dst);
        const int old = lua_gettop(vm);
        if (lua_istable(vm, old) && lua_istable(vm, old - 1)) {
            if (!reserveKeys(vm, old, old - 1, undo)) return false;
        } else if (!undo && lua_isnil(vm, old)) {
            lua_pushvalue(vm, old - 2);
            lua_pushlightuserdata(vm, nullptr);
            lua_rawset(vm, dst);
        } else if (undo && lua_islightuserdata(vm, old) && !lua_touserdata(vm, old)) {
            lua_pushvalue(vm, old - 2);
            lua_pushnil(vm);
            lua_rawset(vm, dst);
        }
        lua_pop(vm, 2);
    }
    return true;
}

int reserveState(lua_State* vm) {
    if (!lua_checkstack(vm, stateStack)) return error(vm, "Lua stack exhausted");
    lua_newtable(vm);
    if (!reserveKeys(vm, 1, 2, false)) return error(vm, "Shared destination table in Lua state");
    lua_pushvalue(vm, 1);
    lua_setglobal(vm, "state");
    return 0;
}

template<bool KeepDefaults>
void restore(lua_State* vm, int dst, int src) {
    // A saved game is authoritative. A Play reload overlays the live values
    // onto the new script, retaining newly declared keys at every depth.
    if constexpr (!KeepDefaults) {
        lua_pushnil(vm);
        while (lua_next(vm, dst)) {
            lua_pop(vm, 1);
            lua_pushvalue(vm, -1);
            lua_rawget(vm, src);
            if (lua_isnil(vm, -1)) {
                lua_pushvalue(vm, -2);
                lua_pushnil(vm);
                lua_rawset(vm, dst);
            }
            lua_pop(vm, 1);
        }
    }
    lua_pushnil(vm);
    while (lua_next(vm, src)) {
        lua_pushvalue(vm, -2);
        lua_rawget(vm, dst);
        if (lua_istable(vm, -1) && lua_istable(vm, -2)) {
            const int old = lua_gettop(vm);
            restore<KeepDefaults>(vm, old, old - 1);
        } else {
            lua_pushvalue(vm, -3);
            lua_pushvalue(vm, -3);
            lua_rawset(vm, dst);
        }
        lua_pop(vm, 2);
    }
}
}

Result<unsigned> PortableLua::saveState(void* bytes, unsigned capacity) {
    if (!vm_) return fail("Lua state is closed");
    FixedWriter out{bytes, capacity, stateSchema};
    if (!out.valid()) return fail("Invalid Lua output buffer");
    if (auto status = writeTable(out); !status) return fail(status.error());
    return out.finish();
}

Status PortableLua::writeTable(FixedWriter& out) {
    if (lua_cpcall(vm_, [](lua_State* vm) {
        auto& out = *static_cast<FixedWriter*>(lua_touserdata(vm, 1));
        lua_newtable(vm);
        if (!pushState(vm) || !saveTable(vm, out, 2, 0))
            return error(vm, "Unsupported Lua state or insufficient output space");
        return 0;
    }, &out)) return failure();
    return {};
}

Status PortableLua::loadState(const void* bytes, unsigned size) {
    if (!vm_) return fail("Lua state is closed");
    FixedReader in{bytes, size, stateSchema};
    if (!in.valid()) return fail("Invalid Lua checkpoint");
    return readTable(in, true);
}

#if !defined(ALPHA_PS1)
Status PortableLua::mergeLiveState(const LiveState& live) {
    if (!vm_) return fail("Lua state is closed");
    FixedReader in{live.bytes, live.size, stateSchema};
    if (!in.valid()) return fail("Invalid Lua checkpoint");
    return readTable<true>(in, true);
}
#endif

template<bool KeepDefaults>
Status PortableLua::readTable(FixedReader& in, bool complete) {
    StateReader input{in, complete};
    if (lua_cpcall(vm_, [](lua_State* vm) {
        auto& input = *static_cast<StateReader*>(lua_touserdata(vm, 1));
        if (!pushState(vm) || !input.table(vm, 0) || (input.complete && !input.in.finish()))
            return error(vm, "Invalid Lua state");
        lua_pushcfunction(vm, reserveState);
        lua_pushvalue(vm, 3);
        lua_pushvalue(vm, 4);
        if (lua_pcall(vm, 2, 0, 0)) {
            reserveKeys(vm, 3, 4, true);
            return lua_error(vm);
        }
        restore<KeepDefaults>(vm, 3, 4);
        if constexpr (KeepDefaults) {
            lua_getfield(vm, LUA_REGISTRYINDEX, "restoreBindings");
            if (lua_isfunction(vm, -1)) {
                lua_pushnil(vm);
                lua_setfield(vm, LUA_REGISTRYINDEX, "restoreBindings");
                lua_call(vm, 0, 0);
            }
        }
        return 0;
    }, &input)) return failure();
    return {};
}

Status PortableLua::write(FixedWriter& out) {
    if (!vm_) return fail("Lua state is closed");
    if (auto status = out.write(awake_, enabled_, started_); !status) return status;
    return writeTable(out);
}

Status PortableLua::verify(FixedReader& in) {
    bool awake, enabled, started;
    if (!readLifecycle(in, awake, enabled, started) || !StateReader{in, false}.table(nullptr, 0))
        return fail("Invalid Lua state");
    return {};
}

Status PortableLua::read(FixedReader& in) {
    if (!vm_) return fail("Lua state is closed");
    bool awake, enabled, started;
    if (!readLifecycle(in, awake, enabled, started)) return fail("Invalid Lua lifecycle");
    if (auto status = readTable(in, false); !status) return status;
    awake_ = awake;
    enabled_ = enabled;
    started_ = started;
    return {};
}

}
