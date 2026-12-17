#include "Bindings.hpp"
#include "PersistentState.hpp"
#include <Alpha/Json/Json.hpp>
#include <cmath>
#include <new>

namespace Alpha::Engine::LuaBindings {
namespace {

constexpr auto metatable = "AlphaEngine.SettingsDraft";
constexpr std::int64_t exactInteger = 1LL << 53;
char nullToken;

void push(lua_State* vm, const Json::Value& value) {
    luaL_checkstack(vm, 4, "settings");
    if (const auto* object = value.getIf<Json::Object>()) {
        lua_newtable(vm);
        for (const auto& [name, child] : *object) {
            lua_pushlstring(vm, name.data(), name.size());
            push(vm, child);
            lua_rawset(vm, -3);
        }
    } else if (const auto* array = value.getIf<Json::Array>()) {
        lua_newtable(vm);
        int i = 0;
        for (const auto& child : *array) {
            push(vm, child);
            lua_rawseti(vm, -2, ++i);
        }
    } else if (const auto* text = value.getIf<std::string>()) lua_pushlstring(vm, text->data(), text->size());
    else if (const auto* flag = value.getIf<bool>()) lua_pushboolean(vm, *flag);
    else if (const auto* number = value.getIf<double>()) lua_pushnumber(vm, *number);
    else if (const auto* n = value.getIf<std::int64_t>(); n && *n >= -exactInteger && *n <= exactInteger)
        lua_pushnumber(vm, static_cast<double>(*n));
    else if (value.getIf<std::nullptr_t>()) lua_pushlightuserdata(vm, &nullToken);
    else luaL_error(vm, "settings integer outside Lua's exact range");
}

struct Reader {
    lua_State* vm;
    const void* ancestors[LuaData::maxDepth]{};
    std::size_t bytes = LuaData::maxBytes;
    unsigned entries = LuaData::maxEntries;

    std::string_view string(int index) {
        std::size_t length;
        const char* data = lua_tolstring(vm, index, &length);
        if (length > bytes) luaL_error(vm, "settings strings too large");
        bytes -= length;
        return {data, length};
    }

    void read(Json::Value& out, const Json::Value* original, unsigned depth = 0) {
        const auto index = lua_gettop(vm);
        switch (lua_type(vm, index)) {
        case LUA_TTABLE: break;
        case LUA_TSTRING: out = string(index); return;
        case LUA_TBOOLEAN: out = lua_toboolean(vm, index) != 0; return;
        case LUA_TNUMBER: {
            const double n = lua_tonumber(vm, index);
            if (!std::isfinite(n)) luaL_error(vm, "settings require finite numbers");
            if (std::abs(n) <= exactInteger && std::trunc(n) == n && !(original && original->getIf<double>()))
                out = static_cast<std::int64_t>(n);
            else out = n;
            return;
        }
        case LUA_TLIGHTUSERDATA:
            if (lua_touserdata(vm, index) == &nullToken) { out = nullptr; return; }
            [[fallthrough]];
        default: luaL_error(vm, "unsupported settings value: %s", luaL_typename(vm, index)); return;
        }
        luaL_checkstack(vm, 4, "settings");
        if (depth >= LuaData::maxDepth) luaL_error(vm, "settings too deep");
        if (lua_getmetatable(vm, index)) luaL_error(vm, "metatables in settings are unsupported");
        ancestors[depth] = lua_topointer(vm, index);
        for (unsigned i = 0; i < depth; ++i)
            if (ancestors[depth] == ancestors[i]) luaL_error(vm, "cycle in settings");

        const auto count = lua_objlen(vm, index);
        const auto* prior = original ? original->getIf<Json::Array>() : nullptr;
        if (count || prior) {
            if (count > entries) luaL_error(vm, "too many settings");
            entries -= static_cast<unsigned>(count);
            auto& array = out.data.emplace<Json::Array>(count);
            lua_pushnil(vm);
            std::size_t found = 0;
            while (lua_next(vm, index)) {
                const auto key = lua_tonumber(vm, -2);
                if (lua_type(vm, -2) != LUA_TNUMBER || key < 1 || key > count || std::trunc(key) != key)
                    luaL_error(vm, "settings arrays require consecutive indices");
                const auto i = static_cast<std::size_t>(key) - 1;
                read(array[i], prior && i < prior->size() ? &(*prior)[i] : nullptr, depth + 1);
                ++found;
                lua_pop(vm, 1);
            }
            if (found != count) luaL_error(vm, "sparse settings array");
            return;
        }
        auto& object = out.data.emplace<Json::Object>();
        lua_pushnil(vm);
        while (lua_next(vm, index)) {
            if (!entries) luaL_error(vm, "too many settings");
            --entries;
            if (lua_type(vm, -2) != LUA_TSTRING) luaL_error(vm, "expected settings field name");
            const auto key = string(-2);
            if (key.empty() || key.find('\0') != key.npos) luaL_error(vm, "invalid settings field name");
            auto& field = object[std::string(key)];
            read(field, original ? original->find(key) : nullptr, depth + 1);
            lua_pop(vm, 1);
        }
        if (const auto* old = original ? original->getIf<Json::Object>() : nullptr)
            for (const auto& [key, _] : *old)
                if (!object.contains(key)) luaL_error(vm, "cannot remove settings field '%s'", key.c_str());
    }
};

bool difference(Json::Value& patch, const Json::Value& baseline) {
    auto* object = patch.getIf<Json::Object>();
    if (!object || !baseline.getIf<Json::Object>()) return patch != baseline;
    for (auto it = object->begin(); it != object->end();) {
        const auto* previous = baseline.find(it->first);
        if (previous && !difference(it->second, *previous)) it = object->erase(it);
        else ++it;
    }
    return !object->empty();
}

struct Draft {
    const detail::SettingsService& service;
    Json::Value baseline{}, edited{};
    std::string error{};

    static void copy(void* destination, const char* data, std::size_t size) noexcept {
        static_cast<std::string*>(destination)->assign(data, size);
    }

    bool snapshot() {
        std::string text;
        if (!service.snapshot(service.context, copy, &text)) { error = std::move(text); return false; }
        auto parsed = Json::Codec{}.parse(text);
        if (!parsed) { error = std::move(parsed).error(); return false; }
        baseline = std::move(*parsed);
        return true;
    }

    bool apply() {
        auto patch = edited;
        if (!difference(patch, baseline)) return true;
        auto text = Json::Codec{}.serialize(patch);
        if (!text) { error = std::move(text).error(); return false; }
        if (!service.apply(service.context, text->data(), text->size(), copy, &error)) return false;
        baseline = std::move(edited);
        return true;
    }
};

int apply(lua_State* vm) {
    auto* draft = *static_cast<Draft**>(luaL_checkudata(vm, lua_upvalueindex(1), metatable));
    if (!draft) return luaL_error(vm, "released settings draft");
    luaL_checktype(vm, 1, LUA_TTABLE);
    lua_settop(vm, 1);
    Reader{vm}.read(draft->edited, &draft->baseline);
    if (!draft->apply()) return luaL_error(vm, "%s", draft->error.c_str());
    return 0;
}

int snapshot(lua_State* vm) {
    const auto& service = *static_cast<const detail::SettingsService*>(lua_touserdata(vm, lua_upvalueindex(1)));
    auto** slot = static_cast<Draft**>(lua_newuserdata(vm, sizeof(Draft*)));
    *slot = nullptr;
    luaL_getmetatable(vm, metatable);
    lua_setmetatable(vm, -2);
    *slot = new (std::nothrow) Draft{service};
    if (!*slot) return luaL_error(vm, "cannot allocate settings draft");
    if (!(*slot)->snapshot()) return luaL_error(vm, "%s", (*slot)->error.c_str());
    lua_pushcclosure(vm, apply, 1);
    push(vm, (*slot)->baseline);
    return 2;
}

}

void pushSettingsFactory(lua_State* vm, const detail::SettingsService* service) {
    if (!service || !service->snapshot || !service->apply) {
        lua_pushnil(vm);
        return;
    }
    luaL_newmetatable(vm, metatable);
    lua_pushcfunction(vm, [](lua_State* state) {
        auto** slot = static_cast<Draft**>(luaL_checkudata(state, 1, metatable));
        delete std::exchange(*slot, nullptr);
        return 0;
    });
    lua_setfield(vm, -2, "__gc");
    lua_pop(vm, 1);
    lua_pushlightuserdata(vm, const_cast<detail::SettingsService*>(service));
    lua_pushcclosure(vm, snapshot, 1);
}

}
