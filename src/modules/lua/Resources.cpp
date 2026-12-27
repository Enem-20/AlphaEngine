#include "Resources.hpp"
#include "NativeValues.hpp"
#include <climits>
#include <Alpha/Engine/Module.hpp>
#include <Alpha/Engine/Asset.hpp>
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/detail/LuaFields.hpp>
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include <cmath>
#include <cstring>
#include <new>
#include <string_view>
#include <utility>

namespace Alpha::Engine::LuaResources {
namespace {

constexpr auto metatable = "AlphaEngine.Resource";
constexpr std::size_t errorCapacity = 512;

struct Handle {
    const LuaAssets* host;
    LuaBindings::Context* context;
    const char* path;
    const AssetSchema* schema{};
    AssetView asset{};
    std::uint64_t epoch{};
    char* error{};
};

Handle& handle(lua_State* vm) {
    luaL_argcheck(vm, lua_type(vm, 1) == LUA_TUSERDATA && lua_objlen(vm, 1) >= sizeof(Handle),
                  1, "expected resource");
    return *static_cast<Handle*>(luaL_checkudata(vm, 1, metatable));
}

int release(lua_State* vm) {
    auto& h = handle(vm);
    if (h.asset.release) h.asset.release(h.asset.token);
    h = {};
    return 0;
}

template<class T> const AssetSchema* schema() {
#if ALPHA_HAS_STATIC_REFLECTION
    return detail::describeAsset<T>();
#else
    static constexpr auto fields = [] {
        struct Table {
            std::array<AssetField, detail::lua::fieldCount<T>()> fields;
            std::size_t size;
        } result{};
        detail::lua::assetFields<T>([&]<auto member, class, bool>(const char* name) {
            result.fields[result.size++] = detail::assetField<T, member>(name);
        });
        return result;
    }();
    static constexpr AssetSchema value{{T::assetType}, fields.fields.data(), fields.size};
    return &value;
#endif
}

const AssetSchema* legacySchema(const AssetView& asset) {
#include "ResourceTypes.inc"
    return nullptr;
}

bool read(Handle& h, const AssetView& expected, char* error) noexcept {
    AssetView next;
    *error = 0;
    bool ok = h.host->loadAsset(h.host->context, h.path, expected.type, &next, error, errorCapacity);
    error[errorCapacity - 1] = 0;
    if (ok && (!next.data || !next.type || (next.release && !next.retain)))
        ok = detail::assetError(error, errorCapacity, "invalid asset snapshot");
    if (ok && expected.type && (next.size != expected.size || next.alignment != expected.alignment ||
                                std::strcmp(next.type, expected.type)))
        ok = detail::assetError(error, errorCapacity, "incompatible asset type");
    if (ok) {
        std::swap(next, h.asset);
        h.schema = h.host->assetSchema ? h.host->assetSchema(&h.asset) : nullptr;
        if (!h.schema) h.schema = legacySchema(h.asset);
        *error = 0;
    } else if (!*error) detail::assetError(error, errorCapacity, "cannot load asset");
    if (next.release) next.release(next.token);
    return ok;
}

const Handle& snapshot(lua_State* vm) {
    auto& h = handle(vm);
    if (!h.host) luaL_error(vm, "released resource");
    if (h.error) {
        const auto epoch = h.host->assetEpoch(h.host->context);
        if (h.epoch != epoch) {
            h.epoch = epoch;
            read(h, h.asset, h.error);
        }
    }
    return h;
}

int failure(lua_State* vm, const char* message) {
    lua_pushnil(vm);
    lua_pushstring(vm, message);
    return 2;
}

Handle& pushHandle(lua_State* vm, const LuaAssets& host, LuaBindings::Context* context,
                   const char* path, std::size_t size, bool watch) {
    const auto length = sizeof(Handle) + size + 1 + (watch ? errorCapacity : 0);
    auto* bytes = static_cast<char*>(lua_newuserdata(vm, length));
    auto* stored = bytes + sizeof(Handle);
    std::memcpy(stored, path, size + 1);
    auto* h = new (bytes) Handle{&host, context, stored};
    if (watch) {
        h->epoch = host.assetEpoch(host.context);
        h->error = stored + size + 1;
        *h->error = 0;
    }
    luaL_getmetatable(vm, metatable);
    lua_setmetatable(vm, -2);
    return *h;
}

template<bool watch>
int loadResource(lua_State* vm) {
    if (lua_gettop(vm) != 1 || lua_type(vm, 1) != LUA_TSTRING)
        return failure(vm, watch ? "expected Resources.watch(path)" : "expected Resources.load(path)");
    std::size_t size{};
    const auto* path = lua_tolstring(vm, 1, &size);
    if (!size || std::memchr(path, 0, size)) return failure(vm, "invalid asset path");
    const auto* host = static_cast<const LuaAssets*>(lua_touserdata(vm, lua_upvalueindex(1)));
    if (!host->loadAsset || (watch && !host->assetEpoch))
        return failure(vm, "asset service is unavailable");
    auto* context = static_cast<LuaBindings::Context*>(lua_touserdata(vm, lua_upvalueindex(2)));
    auto& h = pushHandle(vm, *host, context, path, size, watch);
    char error[errorCapacity];
    return read(h, {}, error) ? 1 : failure(vm, error);
}

int reload(lua_State* vm) {
    const auto& h = snapshot(vm);
    if (h.error && *h.error) return failure(vm, h.error);
    auto& copy = pushHandle(vm, *h.host, h.context, h.path, std::strlen(h.path), false);
    if (!h.error) {
        char error[errorCapacity];
        return read(copy, h.asset, error) ? 1 : failure(vm, error);
    }
    if (h.asset.retain) h.asset.retain(h.asset.token);
    copy.asset = h.asset;
    copy.schema = h.schema;
    return 1;
}

std::size_t checkedIndex(lua_State* vm, int argument, std::size_t count) {
    luaL_checktype(vm, argument, LUA_TNUMBER);
    const auto n = lua_tonumber(vm, argument);
    luaL_argcheck(vm, n >= 1 && n <= static_cast<lua_Number>(count) && std::trunc(n) == n,
                  argument, "expected a 1-based index in range");
    return static_cast<std::size_t>(n) - 1;
}

template<class T> const T& checked(lua_State* vm) {
    const auto* data = snapshot(vm).asset.get<T>();
    if (!data) luaL_error(vm, "expected a %s", T::assetType);
    return *data;
}

int pixel(lua_State* vm) {
    const auto& texture = checked<Texture>(vm);
    const auto x = checkedIndex(vm, 2, texture.width);
    const auto y = checkedIndex(vm, 3, texture.height);
    if (y >= texture.pixels.size() / 4 / texture.width)
        return luaL_error(vm, "incomplete texture data");
    const auto offset = 4 * (y * texture.width + x);
    for (unsigned i = 0; i < 4; ++i) lua_pushinteger(vm, texture.pixels[offset + i]);
    return 4;
}

int sample(lua_State* vm) {
    const auto& clip = checked<AudioClip>(vm);
    const auto frame = checkedIndex(vm, 2, clip.frames());
    const auto channel = checkedIndex(vm, 3, clip.channels);
    lua_pushnumber(vm, clip.samples[frame * clip.channels + channel]);
    return 1;
}

int vertex(lua_State* vm) {
    const auto& model = checked<Model>(vm);
    const auto& v = model.vertices[checkedIndex(vm, 2, model.vertices.size())];
    lua_pushnumber(vm, v.x);
    lua_pushnumber(vm, v.y);
    lua_pushnumber(vm, v.z);
    lua_pushnumber(vm, v.nx);
    lua_pushnumber(vm, v.ny);
    lua_pushnumber(vm, v.nz);
    lua_pushnumber(vm, v.u);
    lua_pushnumber(vm, v.v);
    return 8;
}

int index(lua_State* vm) {
    const auto& model = checked<Model>(vm);
    const auto i = checkedIndex(vm, 2, model.indices.size());
    lua_pushnumber(vm, static_cast<lua_Number>(model.indices[i]) + 1);
    return 1;
}

int method(lua_State* vm) {
    const auto& h = snapshot(vm);
    if (!h.schema || std::strcmp(h.asset.type, lua_tostring(vm, lua_upvalueindex(1))))
        return luaL_error(vm, "incorrect resource method receiver");
    return LuaBindings::invokeAsset(vm, *h.context, h.schema->type, h.asset.data,
                                    lua_tostring(vm, lua_upvalueindex(2)));
}

int fieldValue(lua_State* vm, const AssetField& field, const void* data) {
    if (!field.count) return LuaBindings::pushValue(vm, field.read(data, 0));
    const auto count = field.count(data);
    if (count > INT_MAX) return luaL_error(vm, "resource field exceeds Lua table capacity");
    lua_createtable(vm, static_cast<int>(count), 0);
    for (std::size_t i = 0; i < count; ++i) {
        LuaBindings::pushValue(vm, field.read(data, i));
        lua_rawseti(vm, -2, static_cast<int>(i + 1));
    }
    return 1;
}

constexpr auto load = &loadResource<false>;
constexpr auto watch = &loadResource<true>;

struct Method {
    std::string_view name;
    lua_CFunction call;
    bool (*accepts)(const AssetView&);
};

template<class T> constexpr Method adapter(std::string_view name, lua_CFunction call) {
    return {name, call, [](const AssetView& asset) { return asset.get<T>() != nullptr; }};
}

#include "ResourceMethods.inc"

int property(lua_State* vm) {
    const auto& h = snapshot(vm);
    if (lua_type(vm, 2) != LUA_TSTRING) return 0;
    std::size_t size{};
    const auto* key = lua_tolstring(vm, 2, &size);
    const std::string_view name{key, size};
    if (name == "path") lua_pushstring(vm, h.path);
    else if (name == "version") lua_pushnumber(vm, static_cast<lua_Number>(h.asset.version));
    else if (name == "type") lua_pushstring(vm, h.asset.type);
    else if (name == "error" && h.error && *h.error) lua_pushstring(vm, h.error);
    else {
        if (h.schema) {
            const auto& schema = *h.schema;
            for (std::size_t i = 0; i < schema.fieldCount; ++i)
                if (name == schema.fields[i].name) return fieldValue(vm, schema.fields[i], h.asset.data);
            for (std::size_t i = 0; i < schema.type.functionCount; ++i)
                if (name == schema.type.functions[i].name)
                    return LuaBindings::pushMethod(vm, h.asset.type, method);
        }
        for (std::size_t i = 0; i < std::size(methods); ++i) {
            const auto& fn = methods[i];
            if (fn.name == name && (!fn.accepts || fn.accepts(h.asset))) {
                lua_rawgeti(vm, lua_upvalueindex(2), static_cast<int>(i + 1));
                return 1;
            }
        }
        if (name == "frames" && h.asset.get<AudioClip>())
            lua_pushnumber(vm, static_cast<lua_Number>(h.asset.get<AudioClip>()->frames()));
        else if (name == "vertexCount" && h.asset.get<Model>())
            lua_pushnumber(vm, static_cast<lua_Number>(h.asset.get<Model>()->vertices.size()));
        else if (name == "indexCount" && h.asset.get<Model>())
            lua_pushnumber(vm, static_cast<lua_Number>(h.asset.get<Model>()->indices.size()));
        else return 0;
    }
    return 1;
}

}

void install(lua_State* vm, const LuaAssets& host, LuaBindings::Context& context) {
    luaL_newmetatable(vm, metatable);
    lua_pushliteral(vm, "Resource");
    lua_setfield(vm, -2, "__metatable");
    lua_pushcfunction(vm, release);
    lua_setfield(vm, -2, "__gc");
    lua_pushcfunction(vm, [](lua_State* state) {
        return luaL_error(state, "resource snapshots are read-only");
    });
    lua_setfield(vm, -2, "__newindex");
    lua_newtable(vm);
    lua_createtable(vm, std::size(methods), 0);
    for (std::size_t i = 0; i < std::size(methods); ++i) {
        lua_pushcfunction(vm, methods[i].call);
        lua_rawseti(vm, -2, static_cast<int>(i + 1));
    }
    lua_pushcclosure(vm, property, 2);
    lua_setfield(vm, -2, "__index");
    lua_pop(vm, 1);

    lua_newtable(vm);
    for (const auto& fn : services) {
        lua_pushlightuserdata(vm, const_cast<LuaAssets*>(&host));
        lua_pushlightuserdata(vm, &context);
        lua_pushcclosure(vm, fn.func, 2);
        lua_setfield(vm, -2, fn.name);
    }
    lua_setglobal(vm, "Resources");
}

}
