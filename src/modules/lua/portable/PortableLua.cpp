#include "PortableLua.hpp"
#include "../Lifecycle.hpp"
#if !defined(ALPHA_PS1) && !defined(ALPHA_LUA51) && !defined(ALPHA_ANDROID_LUAJIT)
#include "../DebugHook.hpp"
#define ALPHA_LUA_DEBUG_HOOK 1
#endif
#include <Alpha/Contracts/Reflection.hpp>
#include <string>
#include "PortableError.hpp"
#include <Alpha/Engine/GameMath.hpp>
#include <Alpha/Engine/Material.hpp>
#include <cstdint>
#include <cstring>
#include <new>

extern "C" {
#include <lua.h>
#if !defined(ALPHA_PS1)
#if !defined(ALPHA_LUA51)
#include <luajit.h>
#if defined(ALPHA_GAME_JIT)
#include <lualib.h>
#endif
#endif
#include <lauxlib.h>
#endif
}

namespace Alpha::Engine {
namespace {

constexpr unsigned alignment = 8;
constexpr unsigned budget = 50000;

using portable::error;

void timeout(lua_State* vm, [[maybe_unused]] lua_Debug* record) {
#if defined(ALPHA_LUA_DEBUG_HOOK)
    if (record->event == LUA_HOOKLINE) return LuaDebug::DebugHook::trace(vm, record);
#endif
    error(vm, "Lua instruction limit exceeded");
}

#if defined(ALPHA_GAME_JIT)
int initializeJit(lua_State* vm) {
    // Initialize CPU flags and trace thresholds without exposing jit controls.
    lua_pushcfunction(vm, luaopen_jit);
    lua_call(vm, 0, 0);
    lua_pushnil(vm);
    lua_setglobal(vm, LUA_JITLIBNAME);
    return 0;
}
#endif

float number(lua_State* vm, int slot) {
    const float value = static_cast<float>(lua_tonumber(vm, slot));
    if (!lua_isnumber(vm, slot) || !__builtin_isfinite(value)) error(vm, "Expected finite coordinate");
    return value;
}

Vec3& vector(lua_State* vm) {
    return *static_cast<Vec3*>(lua_touserdata(vm, lua_upvalueindex(1)));
}

int coordinates(lua_State* vm) {
    const auto& v = vector(vm);
    lua_pushnumber(vm, v.x);
    lua_pushnumber(vm, v.y);
    lua_pushnumber(vm, v.z);
    return 3;
}

float* component(lua_State* vm) {
    auto& v = vector(vm);
    std::size_t size;
    const char* key = lua_tolstring(vm, 2, &size);
    if (!key || size != 1) return nullptr;
    switch (*key) {
    case 'x': return &v.x;
    case 'y': return &v.y;
    case 'z': return &v.z;
    }
    return nullptr;
}

#if ALPHA_HAS_STATIC_REFLECTION
consteval const char* setterName(std::string_view field) {
    std::string result = "set";
    result += field;
    auto& initial = result[3];
    if (initial >= 'a' && initial <= 'z') initial -= 'a' - 'A';
    return std::define_static_string(result);
}
#endif

void bindVector(lua_State* vm, Vec3& value, const char* name, const char* setter) {
    auto bind = [&](const char* key, lua_CFunction fn) {
        lua_pushlightuserdata(vm, &value);
        lua_pushcclosure(vm, fn, 1);
        lua_setfield(vm, -2, key);
    };
    lua_newuserdata(vm, 0);
    lua_createtable(vm, 0, 3);
    bind("__index", [](lua_State* vm) {
        auto* axis = component(vm);
        if (!axis) return 0;
        lua_pushnumber(vm, *axis);
        return 1;
    });
    bind("__newindex", [](lua_State* vm) {
        auto* axis = component(vm);
        if (!axis) return error(vm, "Expected x, y or z");
        *axis = number(vm, 3);
        return 0;
    });
    bind("__call", coordinates);
    lua_setmetatable(vm, -2);
    lua_setfield(vm, -2, name);
    bind(setter, [](lua_State* vm) {
        const int i = lua_istable(vm, 1) ? 2 : 1;
        vector(vm) = {number(vm, i), number(vm, i + 1), number(vm, i + 2)};
        return 0;
    });
    lua_getfield(vm, -1, setter);
    lua_setfield(vm, -3, setter);
    lua_pushlightuserdata(vm, &value);
    lua_pushcclosure(vm, coordinates, 1);
    lua_setfield(vm, -3, name);
}

const char* identifier(lua_State* vm, int slot) {
    if (lua_type(vm, slot) != LUA_TSTRING) return nullptr;
    std::size_t size;
    const auto* name = lua_tolstring(vm, slot, &size);
    return size && std::strlen(name) == size ? name : nullptr;
}

using Parameter = MaterialParameter::Kind;

int setParameter(lua_State* vm) {
    const auto& bindings = *static_cast<const PortableLua::Bindings*>(lua_touserdata(vm, lua_upvalueindex(1)));
    auto* material = bindings.material(bindings.object);
    if (!material) return error(vm, "Missing Material component");
    const auto kind = static_cast<Parameter>(lua_tointeger(vm, lua_upvalueindex(2)));
    const int index = lua_type(vm, 1) == LUA_TUSERDATA ? 2 : 1;
    const auto* key = identifier(vm, index);
    if (!key) return error(vm, "Missing material parameter");
    const int pos = index + 1;
    bool ok{};
    switch (kind) {
    case Parameter::Float: ok = bool(material->setFloat(key, number(vm, pos))); break;
    case Parameter::Int: {
        const auto v = lua_tonumber(vm, pos);
        if (!lua_isnumber(vm, pos) || !(v >= -2147483648. && v <= 2147483647.) || v != int(v))
            return error(vm, "Expected an integer");
        ok = bool(material->setInt(key, int(v)));
        break;
    }
    case Parameter::Bool:
        if (!lua_isboolean(vm, pos)) return error(vm, "Expected a boolean");
        ok = bool(material->setBool(key, lua_toboolean(vm, pos)));
        break;
    case Parameter::Vec2:
        ok = bool(material->setVec2(key, number(vm, pos), number(vm, pos+1)));
        break;
    case Parameter::Vec3:
        ok = bool(material->setVec3(key, number(vm, pos), number(vm, pos+1), number(vm, pos+2)));
        break;
    case Parameter::Vec4:
        ok = bool(material->setVec4(key, number(vm, pos), number(vm, pos+1), number(vm, pos+2), number(vm, pos+3)));
        break;
    case Parameter::Texture:
        if (const auto* path = identifier(vm, pos)) ok = bool(material->setTexture(key, path));
        break;
    }
    lua_pushboolean(vm, ok);
    if (ok) return 1;
    lua_pushliteral(vm, "Invalid material parameter or storage exhausted");
    return 2;
}

template<bool Write>
int field(lua_State* vm) {
    const auto& bindings = *static_cast<const PortableLua::Bindings*>(lua_touserdata(vm, lua_upvalueindex(1)));
    const auto* type = lua_tostring(vm, lua_upvalueindex(2));
    const auto* key = identifier(vm, 2);
    if (!key) return Write ? error(vm, "Invalid component field") : 0;
    double value{};
    bool boolean{};
    if constexpr (Write) {
        if (lua_type(vm, 3) == LUA_TSTRING && bindings.text) {
            std::size_t length{};
            const char* text = lua_tolstring(vm, 3, &length);
            if (!bindings.text(bindings.object, type, key, text, length, true))
                return error(vm, "Unknown or incompatible text field");
            return 0;
        }
        boolean = lua_isboolean(vm, 3);
        if (!boolean && lua_type(vm, 3) != LUA_TNUMBER) return error(vm, "Expected a number, boolean or string");
        value = boolean ? lua_toboolean(vm, 3) : lua_tonumber(vm, 3);
        if (!__builtin_isfinite(value)) return error(vm, "Expected a finite number");
    }
    if (!bindings.field(bindings.object, type, key, value, Write, &boolean)) {
        if constexpr (Write) return error(vm, "Unknown or incompatible component field");
        std::size_t length{};
        const char* text{};
        if (bindings.text && bindings.text(bindings.object, type, key, text, length, false)) {
            lua_pushlstring(vm, text, length);
            return 1;
        }
        if (bindings.material && !std::strcmp(type, "Material")) {
            static constexpr const char* methods[]{"setFloat", "setInt", "setBool", "setVec2", "setVec3", "setVec4", "setTexture"};
            for (unsigned i = 0; i < sizeof(methods) / sizeof(*methods); ++i) {
                if (std::strcmp(key, methods[i])) continue;
                lua_pushvalue(vm, lua_upvalueindex(1));
                lua_pushinteger(vm, i);
                lua_pushcclosure(vm, setParameter, 2);
                return 1;
            }
        }
        return 0;
    }
    if constexpr (Write) return 0;
    if (boolean) lua_pushboolean(vm, value != 0);
    else lua_pushnumber(vm, value);
    return 1;
}

int format(lua_State* vm) {
    const auto* pattern = identifier(vm, 1);
    if (!pattern) return error(vm, "Expected a format string");
    char output[512];
    unsigned n{};
    int arg = 2;
    auto append = [&](char c) {
        if (n >= sizeof(output)) {
            error(vm, "Formatted value exceeds buffer");
            return;
        }
        output[n++] = c;
    };
    for (auto* p = pattern; *p; ++p) {
        if (*p != '%') { append(*p); continue; }
        if (*++p == '%') { append('%'); continue; }
        if (*p == 's') {
            const auto* text = lua_tostring(vm, arg++);
            if (!text) return error(vm, "Expected text");
            while (*text) append(*text++);
            continue;
        }
        unsigned precision = 6;
        if (*p == '.') {
            ++p;
            if (*p < '0' || *p > '9') return error(vm, "Invalid precision");
            precision = unsigned(*p++ - '0');
        }
        if (*p != 'f' && *p != 'd' && *p != 'i') return error(vm, "Invalid format specifier");
        if (!lua_isnumber(vm, arg)) return error(vm, "Expected a number");
        double v = lua_tonumber(vm, arg++);
        if (!(v >= -2147483648. && v <= 2147483647.)) return error(vm, "Number out of range");
        if (v < 0) { append('-'); v = -v; }
        unsigned divisor = 1;
        if (*p != 'f') precision = 0;
        for (unsigned i = 0; i < precision; ++i) divisor *= 10;
        if (*p == 'f') v += .5 / divisor;
        const unsigned whole = unsigned(v);
        char digits[10];
        unsigned used{};
        for (unsigned rest = whole; ; rest /= 10) {
            digits[used++] = char('0' + rest % 10);
            if (rest < 10) break;
        }
        while (used) append(digits[--used]);
        if (precision) {
            append('.');
            const unsigned fraction = unsigned((v - whole) * divisor);
            while (divisor > 1) {
                divisor /= 10;
                append(char('0' + (fraction / divisor) % 10));
            }
        }
    }
    lua_pushlstring(vm, output, n);
    return 1;
}

int componentProxy(lua_State* vm, int slot) {
    lua_pushvalue(vm, slot);
    lua_rawget(vm, lua_upvalueindex(3));
    if (!lua_isnil(vm, -1)) return 1;
    lua_pop(vm, 1);
    lua_newuserdata(vm, 0);
    lua_createtable(vm, 0, 2);
    auto bind = [&](const char* key, lua_CFunction call) {
        lua_pushvalue(vm, lua_upvalueindex(2));
        lua_pushvalue(vm, slot);
        lua_pushcclosure(vm, call, 2);
        lua_setfield(vm, -2, key);
    };
    bind("__index", field<false>);
    bind("__newindex", field<true>);
    lua_setmetatable(vm, -2);
    lua_pushvalue(vm, slot);
    lua_pushvalue(vm, -2);
    lua_rawset(vm, lua_upvalueindex(3));
    return 1;
}

int getComponent(lua_State* vm) {
    const int slot = lua_istable(vm, 1) ? 2 : 1;
    const auto* name = identifier(vm, slot);
    if (!name) return 0;
    if (!std::strcmp(name, "Transform")) {
        lua_pushvalue(vm, lua_upvalueindex(1));
        return 1;
    }
    auto* bindings = static_cast<PortableLua::Bindings*>(lua_touserdata(vm, lua_upvalueindex(2)));
    double unused{};
    if (!bindings || !bindings->field || !bindings->field(bindings->object, name, nullptr, unused, false, nullptr)) return 0;
    return componentProxy(vm, slot);
}

struct Widget {
    PortableLua::Bindings binding;
    struct {
        void* context;
        decltype(PortableLua::Widgets::component) component;
        decltype(PortableLua::Widgets::field) field;
    } ui;
};

template<bool Add>
int widgetComponent(lua_State* vm) {
    auto* widget = static_cast<Widget*>(lua_touserdata(vm, lua_upvalueindex(2)));
    const auto* type = identifier(vm, 2);
    if (!type) return error(vm, "Expected UI component name");
    auto& ui = widget->ui;
    if (!ui.component(ui.context, widget->binding.id, type, Add)) {
        if constexpr (Add) return error(vm, "Invalid or duplicate UI component");
        return 0;
    }
    return componentProxy(vm, 2);
}

unsigned widgetId(lua_State* vm, int slot = 2) {
    if (lua_istable(vm, slot)) lua_getfield(vm, slot, "id");
    else lua_pushvalue(vm, slot);
    const auto value = lua_tonumber(vm, -1);
    lua_pop(vm, 1);
    return value > 0 && value <= 4294967295. && unsigned(value) == value ? unsigned(value) : 0;
}

struct WidgetApi {
    PortableLua::Widgets ui;
    PortableLua::WidgetLinks links;
};

WidgetApi& widgetApi(lua_State* vm) {
    return *static_cast<WidgetApi*>(lua_touserdata(vm, lua_upvalueindex(1)));
}

template<bool Create>
int widgetObject(lua_State* vm) {
    auto& [ui, links] = widgetApi(vm);
    unsigned id{};
    if constexpr (Create) id = ui.create(ui.context);
    else if (lua_gettop(vm) >= 3 && links.find) {
        const auto* screen = identifier(vm, 2);
        const auto* key = identifier(vm, 3);
        if (!screen || (!key && !lua_isnil(vm, 3))) return 0;
        id = links.find(ui.context, screen, key);
    } else id = widgetId(vm);
    if (!id || !ui.component(ui.context, id, nullptr, false)) {
        if constexpr (Create) return error(vm, "Cannot allocate UI object");
        return 0;
    }
    lua_createtable(vm, 0, 3);
    lua_pushnumber(vm, id);
    lua_setfield(vm, -2, "id");
    auto* w = new (lua_newuserdata(vm, sizeof(Widget))) Widget{};
    w->ui = {ui.context, ui.component, ui.field};
    w->binding = {w, [](void* ptr, const char* type, const char* key, double& value, bool write, bool* boolean) {
        auto& item = *static_cast<Widget*>(ptr);
        return item.ui.field(item.ui.context, item.binding.id, type, key, value, write, boolean, nullptr, nullptr);
    }, id, [](void* ptr, const char* type, const char* key, const char*& text, std::size_t& length, bool write) {
        auto& item = *static_cast<Widget*>(ptr);
        double unused{};
        return item.ui.field(item.ui.context, item.binding.id, type, key, unused, write, nullptr, &text, &length);
    }};
    lua_newtable(vm);
    auto bind = [&](const char* name, lua_CFunction function) {
        lua_pushnil(vm);
        lua_pushvalue(vm, -3);
        lua_pushvalue(vm, -3);
        lua_pushcclosure(vm, function, 3);
        lua_setfield(vm, -4, name);
    };
    bind("getComponent", widgetComponent<false>);
    bind("addComponent", widgetComponent<true>);
    lua_pop(vm, 2);
    return 1;
}

void bindWidgets(lua_State* vm, const PortableLua::Widgets& ui, const PortableLua::WidgetLinks* links) {
    lua_createtable(vm, 0, links ? 6 : 3);
    new (lua_newuserdata(vm, sizeof(WidgetApi))) WidgetApi{ui, links ? *links : PortableLua::WidgetLinks{}};
    auto bind = [&](const char* name, lua_CFunction function) {
        lua_pushvalue(vm, -1);
        lua_pushcclosure(vm, function, 1);
        lua_setfield(vm, -3, name);
    };
    bind("createObject", widgetObject<true>);
    bind("findObject", widgetObject<false>);
    if (links) {
        bind("publish", [](lua_State* vm) {
            auto& api = widgetApi(vm);
            auto* key = identifier(vm, 2);
            lua_pushboolean(vm, key && api.links.publish(api.ui.context, key));
            return 1;
        });
        bind("name", [](lua_State* vm) {
            auto& api = widgetApi(vm);
            auto* key = identifier(vm, 3);
            lua_pushboolean(vm, key && api.links.name(api.ui.context, widgetId(vm), key));
            return 1;
        });
        bind("attach", [](lua_State* vm) {
            auto& api = widgetApi(vm);
            auto parent = widgetId(vm, 3);
            lua_pushboolean(vm, (parent || lua_isnil(vm, 3)) && api.links.attach(api.ui.context, widgetId(vm), parent));
            return 1;
        });
    }
    bind("destroyObject", [](lua_State* vm) {
        auto& widgets = widgetApi(vm).ui;
        lua_pushboolean(vm, widgets.destroy(widgets.context, widgetId(vm)));
        return 1;
    });
    lua_pop(vm, 1);
    lua_setglobal(vm, "ui");
    for (unsigned i=0; auto* type=ui.type(i); ++i) {
        lua_pushstring(vm,type);
        lua_pushcclosure(vm, [](lua_State* vm) {
            if (lua_gettop(vm) != 1 || !lua_istable(vm, 1)) return error(vm,"Expected a UI property table");
            lua_pushvalue(vm,lua_upvalueindex(1));
            lua_setfield(vm,1,"kind");
            return 1;
        },1);
        lua_setglobal(vm,type);
    }
}

struct Instance {
    Transform& target;
    const PortableLua::Bindings* bindings;
    const PortableLua::Widgets* widgets;
    const PortableLua::WidgetLinks* links;
};

struct Source {
    const char* text;
    unsigned size;
};

const char* readSource(lua_State*, void* ptr, std::size_t* size) {
    auto& source = *static_cast<Source*>(ptr);
    *size = source.size;
    source.size = 0;
    return *size ? source.text : nullptr;
}

int loadWidgets(lua_State* vm) {
    static constexpr unsigned char source[] = {
#embed "Widgets.lua"
    };
    Source input{reinterpret_cast<const char*>(source), sizeof(source)};
    if (lua_load(vm, readSource, &input, "widgets")) return lua_error(vm);
    lua_pushcfunction(vm, [](lua_State* vm) {
        lua_settop(vm,2);
        return lua_next(vm,1) ? 2 : 0;
    });
    lua_call(vm,1,1);
    lua_setfield(vm,LUA_REGISTRYINDEX,"widgets");
    return 0;
}

#if !defined(ALPHA_PS1)
int loadLiveBindings(lua_State* vm) {
    static constexpr unsigned char code[] = {
#embed "LiveBindings.lua"
    };
    Source input{reinterpret_cast<const char*>(code), sizeof(code)};
    if (lua_load(vm, readSource, &input, "live widget state")) return lua_error(vm);
    lua_call(vm, 0, 1);
    lua_setfield(vm, LUA_REGISTRYINDEX, "restoreBindings");
    return 0;
}
#endif

struct GraphCall {
    const char* name;
    const float* args;
    unsigned count;
    float result;
    static int run(lua_State*);
};

#if defined(LUAJIT_VERSION)
constexpr int graphSlot = static_cast<int>(Event::OnDestroy) + 2;
#endif

int cacheHooks(lua_State* vm) {
#if defined(LUAJIT_VERSION)
    // lua_cpcall creates a new C closure per invocation. Cache this one in
    // the protected setup phase so even a long series of calls fits 64 KiB.
    lua_pushcfunction(vm, GraphCall::run);
    lua_rawseti(vm, LUA_REGISTRYINDEX, graphSlot);
#endif
    lua_getfield(vm,LUA_REGISTRYINDEX,"widgets");
    if (!lua_isnil(vm,-1)) {
        lua_getglobal(vm,"Update");
        lua_call(vm,1,1);
        lua_setglobal(vm,"Update");
        lua_pushnil(vm);
        lua_setfield(vm,LUA_REGISTRYINDEX,"widgets");
    } else lua_pop(vm,1);
    return LuaLifecycle::bindLifecycle(vm, [&](const char* name) { lua_getglobal(vm, name); },
        [&](int index) { lua_rawseti(vm, LUA_REGISTRYINDEX, index); });
}

}

struct alignas(alignment) PortableLua::Block {
    Block* next{};
    unsigned capacity{};
    bool free{true};

    void* data() { return this + 1; }

    void merge() {
        if (!next || !next->free) return;
        capacity += sizeof(Block) + next->capacity;
        next = next->next;
    }

    void split(unsigned bytes) {
        if (capacity - bytes < sizeof(Block) + alignment) return;
        auto* rest = new (static_cast<char*>(data()) + bytes) Block{next, capacity - bytes - unsigned(sizeof(Block))};
        rest->merge();
        next = rest;
        capacity = bytes;
    }
};

void* PortableLua::allocate(void* context, void* ptr, std::size_t old, std::size_t size) {
    auto& self = *static_cast<PortableLua*>(context);
    Block* block = ptr ? static_cast<Block*>(ptr) - 1 : nullptr;
    if (!size) {
        if (block) {
            self.used_ -= block->capacity;
            block->free = true;
            block->merge();
        }
        return nullptr;
    }
    if (size > ~0u - alignment) return nullptr;
    const auto rounded = unsigned(size + alignment - 1) & ~(alignment - 1);
    if (block) {
        const unsigned original = block->capacity;
        while (rounded > block->capacity && block->next && block->next->free) block->merge();
        if (rounded <= block->capacity) {
            block->split(rounded);
            self.used_ += block->capacity - original;
            return ptr;
        }
        block->split(original);
    }
    for (auto* candidate = self.first_; candidate; candidate = candidate->next) {
        if (!candidate->free) continue;
        while (candidate->next && candidate->next->free) candidate->merge();
        if (candidate->capacity < rounded) continue;
        candidate->split(rounded);
        candidate->free = false;
        self.used_ += candidate->capacity;
        if (block) {
            std::memcpy(candidate->data(), ptr, old);
            self.used_ -= block->capacity;
            block->free = true;
            block->merge();
        }
        return candidate->data();
    }
    return nullptr;
}

int PortableLua::prepare(lua_State* vm) {
    auto& instance = *static_cast<Instance*>(lua_touserdata(vm, 1));
    auto& target = instance.target;
    lua_settop(vm, 0);
    lua_createtable(vm, 0, 8);
    if (instance.bindings) {
        lua_pushnumber(vm, instance.bindings->id);
        lua_setfield(vm, -2, "id");
    }
    lua_createtable(vm, 0, 6);
#if ALPHA_HAS_STATIC_REFLECTION
    static constexpr auto fields = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^Transform, std::meta::access_context::unprivileged()));
    template for (constexpr auto field : fields) {
        if constexpr (std::meta::dealias(std::meta::type_of(field)) == ^^Vec3) {
            constexpr auto name = std::meta::identifier_of(field);
            bindVector(vm, target.[:field:], std::define_static_string(name), setterName(name));
        }
    }
#else
#include "Transform.inc"
#endif
    if (instance.bindings) {
        new (lua_newuserdata(vm, sizeof(Bindings))) Bindings(*instance.bindings);
        lua_newtable(vm);
    } else {
        lua_pushnil(vm);
        lua_pushnil(vm);
    }
    lua_pushcclosure(vm, getComponent, 3);
    lua_setfield(vm, -2, "getComponent");
    lua_newtable(vm);
    lua_pushvalue(vm, -1);
    lua_setglobal(vm, "state");
    lua_setfield(vm, -2, "state");
    lua_pushvalue(vm, -1);
    lua_setglobal(vm, "ctx");
    lua_setglobal(vm, "self");
    lua_newtable(vm);
    lua_setglobal(vm, "engine");
    lua_createtable(vm, 0, 1);
    lua_pushcfunction(vm, format);
    lua_setfield(vm, -2, "format");
    lua_setglobal(vm, "string");
    lua_newtable(vm);
    lua_setglobal(vm, "cpp");
    if (instance.widgets) bindWidgets(vm, *instance.widgets, instance.links);
    lua_pushcfunction(vm, [](lua_State* vm) {
        lua_settop(vm, 1);
        return lua_error(vm);
    });
    lua_setglobal(vm, "error");
    lua_pushcfunction(vm, [](lua_State* vm) {
        if (!lua_toboolean(vm, 1)) return error(vm, lua_isstring(vm, 2) ? lua_tostring(vm, 2) : "Assertion failed");
        return lua_gettop(vm);
    });
    lua_setglobal(vm, "assert");
    lua_pushcfunction(vm, [](lua_State* vm) {
        lua_pushstring(vm, lua_typename(vm, lua_type(vm, 1)));
        return 1;
    });
    lua_setglobal(vm, "type");
    lua_createtable(vm, 0, 3);
    lua_pushnumber(vm, 3.141592653589793);
    lua_setfield(vm, -2, "pi");
    lua_pushcfunction(vm, [](lua_State* vm) {
        lua_pushnumber(vm, GameMath::sin(number(vm, 1)));
        return 1;
    });
    lua_setfield(vm, -2, "sin");
    lua_pushcfunction(vm, [](lua_State* vm) {
        lua_pushnumber(vm, GameMath::sin(number(vm, 1) + 1.5707963267948966));
        return 1;
    });
    lua_setfield(vm, -2, "cos");
    lua_setglobal(vm, "math");
    return 0;
}

#if !defined(ALPHA_PS1)
Status PortableLua::checkSyntax(const char* source, std::size_t size) {
    if (!source) return fail("Missing Lua source");
#if defined(ALPHA_LUA51)
    // Lua 5.1 has no text-only mode. Match open() before loading a chunk.
    if (size && *source == 27) return fail("Expected Lua source");
#endif
    auto* vm = luaL_newstate();
    if (!vm) return fail("Insufficient Lua memory");
    Status result;
#if defined(ALPHA_LUA51)
    const auto invalid = luaL_loadbuffer(vm, source, size, "=source");
#else
    const auto invalid = luaL_loadbufferx(vm, source, size, "=source", "t");
#endif
    if (invalid) {
        const char* error = lua_tostring(vm, -1);
        result = fail(error ? error : "Lua syntax error");
    }
    lua_close(vm);
    return result;
}
#endif

Status PortableLua::failure() {
    const char* message = lua_type(vm_, -1) == LUA_TSTRING ? lua_tostring(vm_, -1) : "Lua error";
    std::strncpy(error_, message, sizeof(error_) - 1);
    error_[sizeof(error_) - 1] = 0;
    lua_pop(vm_, 1);
    return fail(error_);
}

#if !defined(ALPHA_PS1)
Status PortableLua::openTrusted(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target) {
    if (vm_) return fail("Lua state already open");
#if defined(ALPHA_GAME_JIT) && defined(ALPHA_LUA_DEBUG_HOOK)
    trusted_ = !LuaDebug::DebugHook::active();
#elif defined(ALPHA_GAME_JIT)
    trusted_ = true;
#endif
    auto result = open(memory, capacity, source, size, target);
    if (!result) trusted_ = false;
    return result;
}
#endif

inline void PortableLua::resetBudget() {
#if defined(ALPHA_GAME_JIT)
    if (trusted_) return;
#endif
#if defined(ALPHA_LUA_DEBUG_HOOK)
    // The debug session is chosen once on the first VM initialization.
    static const int mask = LUA_MASKCOUNT | (LuaDebug::DebugHook::active() ? LUA_MASKLINE : 0);
#else
    constexpr int mask = LUA_MASKCOUNT;
#endif
    lua_sethook(vm_, timeout, mask, budget);
}

Status PortableLua::open(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target,
                         const Bindings* deferred) {
    return open(memory, capacity, source, size, target, deferred, nullptr);
}

Status PortableLua::open(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target,
                         const Bindings* deferred, const Widgets* widgets) {
    return open(memory, capacity, source, size, target, deferred, widgets, nullptr);
}

#if !defined(ALPHA_PS1)
Status PortableLua::open(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target,
                         const Bindings* deferred, const Widgets* widgets, const WidgetLinks* links) {
    return open(memory, capacity, source, size, target, deferred, widgets, links, {});
}

Status PortableLua::open(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target,
                         const Bindings* deferred, const Widgets* widgets, const WidgetLinks* links, SourcePath path) {
    return open(memory, capacity, source, size, target, deferred, widgets, links, path, nullptr);
}
Status PortableLua::open(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target,
                         const Bindings* deferred, const Widgets* widgets, const WidgetLinks* links, SourcePath path,
                         const LiveState* live) {
#else
Status PortableLua::open(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target,
                         const Bindings* deferred, const Widgets* widgets, const WidgetLinks* links) {
#endif
    if (links && (!widgets || !links->find || !links->name || !links->publish || !links->attach))
        return fail("Incomplete widget links");
    if (widgets && (!widgets->type || !widgets->create || !widgets->destroy || !widgets->component || !widgets->field))
        return fail("Invalid UI bindings");
    if (vm_) return fail("Lua state already open");
    if (!memory || capacity < 4096 || reinterpret_cast<std::uintptr_t>(memory) % alignment)
        return fail("Lua requires aligned storage");
    if (!source || !size || *source == 27) return fail("Expected Lua source");
    first_ = new (memory) Block{nullptr, capacity - unsigned(sizeof(Block))};
    vm_ = lua_newstate(allocate, this);
    if (!vm_) {
        release();
        return fail("Insufficient Lua memory");
    }
#if defined(LUAJIT_VERSION)
    if (!trusted_) luaJIT_setmode(vm_, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_OFF);
#endif
#if defined(ALPHA_GAME_JIT)
    if (trusted_ && lua_cpcall(vm_, initializeJit, nullptr)) {
        auto result = failure();
        release();
        return result;
    }
#endif
    const auto original = target;
    Source input{source, size};
    Instance instance{target, deferred, widgets, links};
    const char* name = "game";
#if defined(ALPHA_LUA_DEBUG_HOOK)
    const auto chunk = LuaDebug::DebugHook::portableChunk(path.file, path.directory, source, size);
    if (!chunk.empty()) name = chunk.c_str();
#elif !defined(ALPHA_PS1)
    if (path.file && *path.file) name = path.file;
#endif
    resetBudget();
    const bool failed = lua_cpcall(vm_, prepare, &instance) || (widgets && lua_cpcall(vm_,loadWidgets,nullptr));
#if !defined(ALPHA_PS1)
    // The first mount and its bindings must already see the previous values.
    if (!failed && live && live->size) {
        if (auto saved = loadState(live->bytes, live->size); !saved) {
            release();
            return saved;
        }
    }
#endif
    if (failed ||
#if !defined(ALPHA_PS1)
        (live && widgets && lua_cpcall(vm_, loadLiveBindings, nullptr)) ||
#endif
        lua_load(vm_, readSource, &input, name) ||
        lua_pcall(vm_, 0, 0, 0) || lua_cpcall(vm_, cacheHooks, nullptr)) {
        auto result = failure();
        release();
        target = original;
        return result;
    }
    if (deferred) return {};
    auto status = setEnabled(true);
    if (!status) {
        release();
        target = original;
    }
    return status;
}

Status PortableLua::event(Event event, float dt) {
    const int id = static_cast<int>(event) + 1;
    lua_rawgeti(vm_, LUA_REGISTRYINDEX, id);
    if (lua_isnil(vm_, -1)) { lua_pop(vm_, 1); return {}; }
    resetBudget();
    const int nargs = LuaLifecycle::arguments(vm_, event, dt);
    if (lua_pcall(vm_, nargs, 0, 0)) return failure();
    return {};
}

Status PortableLua::setEnabled(bool enabled) {
    if (!vm_) return fail("Lua state is closed");
    if (enabled && !awake_) {
        if (auto status = event(Event::Awake); !status) return status;
        awake_ = true;
    }
    if (enabled != enabled_) {
        if (auto status = event(enabled ? Event::OnEnable : Event::OnDisable); !status) return status;
        enabled_ = enabled;
    }
    if (enabled && !started_) {
        if (auto status = event(Event::Start); !status) return status;
        started_ = true;
    }
    return {};
}

Status PortableLua::update(float dt) {
    if (!vm_) return fail("Lua state is closed");
    if (!__builtin_isfinite(dt) || dt < 0) return fail("Invalid timestep");
    if (!enabled_) return {};
    return event(Event::Update, dt);
}

int GraphCall::run(lua_State* vm) {
    auto& c = *static_cast<GraphCall*>(lua_touserdata(vm, 1));
    lua_getglobal(vm, c.name);
    if (!lua_isfunction(vm, -1)) {
        lua_pushliteral(vm, "Missing Lua graph function");
        return lua_error(vm);
    }
    for (unsigned i = 0; i < c.count; ++i) lua_pushnumber(vm, c.args[i]);
    lua_call(vm, int(c.count), 1);
    if (lua_type(vm, -1) != LUA_TNUMBER) {
        lua_pushliteral(vm, "Lua graph function must return a number");
        return lua_error(vm);
    }
    c.result = float(lua_tonumber(vm, -1));
    return 0;
}

Result<float> PortableLua::invoke(const char* name, const float* args, unsigned count) {
    if (!vm_ || !enabled_) return fail("Lua state is inactive");
    if (!name || !*name || count > 3 || (count && !args)) return fail("Invalid graph call");
    for (unsigned i = 0; i < count; ++i)
        if (!__builtin_isfinite(args[i])) return fail("Invalid Lua argument");
    GraphCall call{name, args, count, 0};
    // Protect both the global lookup (which may intern a key) and the call.
    resetBudget();
#if defined(LUAJIT_VERSION)
    lua_rawgeti(vm_, LUA_REGISTRYINDEX, graphSlot);
    lua_pushlightuserdata(vm_, &call);
    if (lua_pcall(vm_, 1, 0, 0)) return fail(failure().error());
#else
    if (lua_cpcall(vm_, GraphCall::run, &call)) return fail(failure().error());
#endif
    if (!__builtin_isfinite(call.result)) return fail("Invalid Lua graph result");
    return call.result;
}

Status PortableLua::close() {
    if (!vm_) return {};
    auto status = setEnabled(false);
    if (awake_) {
        auto destroyed = event(Event::OnDestroy);
        if (status) status = destroyed;
    }
    release();
    return status;
}

void PortableLua::release() {
    if (vm_) lua_close(vm_);
    vm_ = nullptr;
    first_ = nullptr;
    used_ = 0;
    awake_ = enabled_ = started_ = false;
#if defined(ALPHA_GAME_JIT)
    trusted_ = false;
#endif
}

PortableLua::~PortableLua() { release(); }

}
