#pragma once

#if !ALPHA_PS1
#include <Alpha/Contracts/LuaDebug.hpp>
#include <charconv>
#include <utility>
#include <vector>

extern "C" {
#include <lua.h>
}

namespace Alpha::LuaDebug {
class DebugStack {
    static std::string value(lua_State* vm) {
        switch (lua_type(vm, -1)) {
        case LUA_TBOOLEAN: return lua_toboolean(vm, -1) ? "true" : "false";
        case LUA_TNUMBER: {
            char buffer[64];
            auto result = std::to_chars(buffer, buffer + sizeof(buffer), lua_tonumber(vm, -1));
            return std::string(buffer, result.ptr);
        }
        case LUA_TSTRING: {
            std::size_t size{};
            auto text = lua_tolstring(vm, -1, &size);
            std::string output = "\"";
            for (std::size_t i = 0; i < size && i < 256; ++i)
                output += static_cast<unsigned char>(text[i]) < 32 ? ' ' : text[i];
            return output + (size > 256 ? "...\"" : "\"");
        }
        default: return lua_typename(vm, lua_type(vm, -1));
        }
    }

  public:
    struct Frame {
        Id source;
        int line;
        std::string name;
        std::vector<std::pair<std::string, std::string>> locals;
    };

    static Id source(std::string_view name) {
        if (name.starts_with("@alpha:")) {
            Id id{};
            std::from_chars(name.data() + 7, name.data() + name.size(), id);
            return id;
        }
        if (!name.starts_with('@')) return 0;
        return pathKey(name.substr(1));
    }
    static int depth(lua_State* vm) {
        lua_Debug frame{};
        int count{};
        while (count < 512 && lua_getstack(vm, count, &frame)) ++count;
        return count;
    }
    static std::vector<Frame> read(lua_State* vm, auto&& known) {
        std::vector<Frame> frames;
        lua_Debug record{};
        for (int i = 0; i < 64 && lua_getstack(vm, i, &record); ++i) {
            if (!lua_getinfo(vm, "nSl", &record) || !record.source || record.currentline < 1) continue;
            const Id id = source(record.source);
            if (!known(id)) continue;
            auto& frame = frames.emplace_back(id, record.currentline, record.name ? record.name : "<chunk>");
            if (!lua_checkstack(vm, 1)) continue;
            for (int slot = 1; slot <= 96; ++slot) {
                const char* name = lua_getlocal(vm, &record, slot);
                if (!name) break;
                if (*name != '(') frame.locals.emplace_back(name, value(vm));
                lua_pop(vm, 1);
            }
        }
        return frames;
    }
};
}
#endif
