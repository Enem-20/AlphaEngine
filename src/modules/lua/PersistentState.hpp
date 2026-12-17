#pragma once

#include <Alpha/Engine/Module.hpp>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}
#include <bit>
#include <cmath>
#include <string_view>

namespace Alpha::Engine::LuaData {

constexpr std::size_t maxBytes = 4 * 1024 * 1024;
constexpr unsigned maxEntries = 65536, maxDepth = 64;
constexpr std::string_view signature = "LST1";

struct Sink {
    WriteBytes write;
    void* context;
    int environment;
};

struct Writer {
    lua_State* vm;
    Sink sink;
    int memo;
    std::size_t written{};
    unsigned entries{}, tables{};

    void put(const char* bytes, std::size_t count) {
        if (count > maxBytes - written || !sink.write(sink.context, bytes, count))
            luaL_error(vm, "cannot write self.state or size limit exceeded");
        written += count;
    }

    template<class T> void integer(T value) {
        char bytes[sizeof(T)];
        for (std::size_t i = 0; i < sizeof(T); ++i)
            bytes[i] = static_cast<char>(value >> (8 * i));
        put(bytes, sizeof(bytes));
    }

    void writeValue(int index, unsigned depth, bool key = false) {
        const auto type = lua_type(vm, index);
        if (key && type != LUA_TNUMBER && type != LUA_TSTRING)
            luaL_error(vm, "self.state keys must be numbers or strings");
        if (type == LUA_TBOOLEAN) {
            put(lua_toboolean(vm, index) ? "T" : "F", 1);
        } else if (type == LUA_TNUMBER) {
            const double n = lua_tonumber(vm, index);
            if (!std::isfinite(n)) luaL_error(vm, "non-finite number in self.state");
            put("N", 1);
            integer(std::bit_cast<std::uint64_t>(n));
        } else if (type == LUA_TSTRING) {
            std::size_t size;
            const char* text = lua_tolstring(vm, index, &size);
            if (size > maxBytes) luaL_error(vm, "oversized string in self.state");
            put("S", 1);
            integer(static_cast<std::uint32_t>(size));
            put(text, size);
        } else if (type == LUA_TTABLE) {
            luaL_checkstack(vm, 5, "self.state");
            if (lua_getmetatable(vm, index)) luaL_error(vm, "metatables in self.state are unsupported");
            lua_pushvalue(vm, index);
            lua_rawget(vm, memo);
            if (!lua_isnil(vm, -1)) {
                put("@", 1);
                integer(static_cast<std::uint32_t>(lua_tointeger(vm, -1)));
                lua_pop(vm, 1);
                return;
            }
            lua_pop(vm, 1);
            if (depth >= maxDepth) luaL_error(vm, "self.state too deep");
            lua_pushvalue(vm, index);
            lua_pushinteger(vm, ++tables);
            lua_rawset(vm, memo);
            put("{", 1);
            lua_pushnil(vm);
            while (lua_next(vm, index)) {
                if (++entries > maxEntries) luaL_error(vm, "too many self.state entries");
                writeValue(lua_gettop(vm) - 1, depth + 1, true);
                writeValue(lua_gettop(vm), depth + 1);
                lua_pop(vm, 1);
            }
            put("}", 1);
        } else {
            luaL_error(vm, "unsupported self.state value: %s", lua_typename(vm, type));
        }
    }
};

inline int encode(lua_State* vm) {
    lua_newtable(vm);
    Writer out{vm, *static_cast<Sink*>(lua_touserdata(vm, 1)), lua_gettop(vm)};
    lua_rawgeti(vm, LUA_REGISTRYINDEX, out.sink.environment);
    lua_pushliteral(vm, "self");
    lua_rawget(vm, -2);
    if (!lua_istable(vm, -1)) return luaL_error(vm, "missing self table");
    lua_pushliteral(vm, "state");
    lua_rawget(vm, -2);
    if (!lua_istable(vm, -1)) return luaL_error(vm, "self.state must be a table");
    out.put(signature.data(), signature.size());
    out.writeValue(lua_gettop(vm), 0);
    return 0;
}

struct Reader {
    lua_State* vm;
    std::string_view data;
    int memo;
    unsigned entries{}, tables{};

    const char* take(std::size_t count) {
        if (count > data.size()) luaL_error(vm, "truncated self.state");
        const char* start = data.data();
        data.remove_prefix(count);
        return start;
    }

    template<class T> T integer() {
        const auto* bytes = reinterpret_cast<const unsigned char*>(take(sizeof(T)));
        T n{};
        for (std::size_t i = 0; i < sizeof(T); ++i)
            n |= static_cast<T>(bytes[i]) << (8 * i);
        return n;
    }

    void readValue(unsigned depth, bool key = false) {
        const auto tag = *take(1);
        if (key && tag != 'N' && tag != 'S') luaL_error(vm, "invalid self.state key");
        switch (tag) {
        case 'T': case 'F':
            lua_pushboolean(vm, tag == 'T');
            break;
        case 'N': {
            const double n = std::bit_cast<double>(integer<std::uint64_t>());
            if (!std::isfinite(n)) luaL_error(vm, "invalid self.state number");
            lua_pushnumber(vm, n);
            break;
        }
        case 'S': {
            const auto size = integer<std::uint32_t>();
            lua_pushlstring(vm, take(size), size);
            break;
        }
        case '@': {
            const auto id = integer<std::uint32_t>();
            if (!id || id > tables) luaL_error(vm, "invalid self.state reference");
            lua_rawgeti(vm, memo, static_cast<int>(id));
            break;
        }
        case '{':
            if (depth >= maxDepth) luaL_error(vm, "self.state too deep");
            luaL_checkstack(vm, 5, "self.state");
            lua_newtable(vm);
            lua_pushvalue(vm, -1);
            lua_rawseti(vm, memo, static_cast<int>(++tables));
            while (!data.starts_with('}')) {
                if (++entries > maxEntries) luaL_error(vm, "too many self.state entries");
                readValue(depth + 1, true);
                lua_pushvalue(vm, -1);
                lua_rawget(vm, -3);
                if (!lua_isnil(vm, -1)) luaL_error(vm, "duplicate self.state key");
                lua_pop(vm, 1);
                readValue(depth + 1);
                lua_rawset(vm, -3);
            }
            data.remove_prefix(1);
            break;
        default:
            luaL_error(vm, "invalid self.state tag");
        }
    }
};

inline void decode(lua_State* vm, std::string_view data) {
    if (data.size() > maxBytes || !data.starts_with(signature))
        luaL_error(vm, "invalid self.state header");
    data.remove_prefix(signature.size());
    lua_newtable(vm);
    Reader in{vm, data, lua_gettop(vm)};
    in.readValue(0);
    if (!lua_istable(vm, -1) || !in.data.empty()) luaL_error(vm, "invalid self.state payload");
    lua_remove(vm, in.memo);
}

}
