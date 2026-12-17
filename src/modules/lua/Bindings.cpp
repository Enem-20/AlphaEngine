#include "VmPool.hpp"
#include "Lifecycle.hpp"
extern "C" {
#include <lua.h>
#include <lauxlib.h>
}

#include <cmath>
#include <cstring>
#include <new>
#include <string_view>

namespace Alpha::Engine::LuaBindings {
namespace {

constexpr const char* metatable = "AlphaEngine.Native";
constexpr std::int64_t exactInteger = 1LL << 53;
char revisionKey, copyKey;

struct Library {
    NativeLease lease;
    std::size_t references = 1;
};

struct alignas(NativeComponentRef) Handle {
    Context* context;
    NativeComponentRef* component{};
    std::uint64_t objectId{};
    const NativeType* type{};
    void* object{};
    void* owner{};
    void (*destroy)(void*) noexcept = nullptr;
    Library* library{};
    bool bound{};
    bool service{};

    void release() {
        if (destroy) destroy(owner);
        if (library && --library->references == 0) {
            library->lease.release(library->lease.token);
            delete library;
        }
        *this = {};
    }
};

Handle* newHandle(lua_State* vm, Context* context, const NativeComponentRef* component = nullptr) {
    const auto extra = component ? sizeof(NativeComponentRef) + component->length + 1 : 0;
    auto* bytes = static_cast<char*>(lua_newuserdata(vm, sizeof(Handle) + extra));
    auto* handle = new (bytes) Handle{context};
    if (component) {
        handle->objectId = context->object->id;
        handle->component = new (bytes + sizeof(Handle)) NativeComponentRef(*component);
        auto* name = bytes + sizeof(Handle) + sizeof(NativeComponentRef);
        std::memcpy(name, component->name, component->length + 1);
        handle->component->name = name;
    }
    luaL_getmetatable(vm, metatable);
    lua_setmetatable(vm, -2);
    return handle;
}

Handle* checkHandle(lua_State* vm) {
    luaL_argcheck(vm, lua_type(vm, 1) == LUA_TUSERDATA && lua_objlen(vm, 1) >= sizeof(Handle),
                  1, "expected C++ object");
    return static_cast<Handle*>(luaL_checkudata(vm, 1, metatable));
}

const char* checkName(lua_State* vm, int index, std::size_t* size = nullptr) {
    luaL_checktype(vm, index, LUA_TSTRING);
    std::size_t length{};
    const char* name = lua_tolstring(vm, index, &length);
    luaL_argcheck(vm, length && !std::memchr(name, 0, length), index, "invalid C++ name");
    if (size) *size = length;
    return name;
}

struct ComponentCache {
    std::uint64_t revision{};
    unsigned misses{};
};

int getComponent(lua_State* vm) {
    const int count = lua_gettop(vm);
    if (count != 1 && !(count == 2 && lua_rawequal(vm, 1, lua_upvalueindex(2))))
        return luaL_error(vm, "expected self:getComponent(name)");
    auto* context = static_cast<Context*>(lua_touserdata(vm, lua_upvalueindex(1)));
    const auto& view = context->view;
    if (lua_rawequal(vm, count, lua_upvalueindex(4))) {
        lua_pushvalue(vm, lua_upvalueindex(3));
        return 1;
    }
    auto& cache = *static_cast<ComponentCache*>(lua_touserdata(vm, lua_upvalueindex(5)));
    const int table = lua_upvalueindex(6);
    if (cache.revision != view.componentRevision || lua_isnil(vm, table)) {
        lua_newtable(vm);
        lua_replace(vm, table);
        cache = {view.componentRevision};
    }
    lua_pushvalue(vm, count);
    lua_rawget(vm, table);
    if (lua_isuserdata(vm, -1) || lua_istable(vm, -1)) return 1;
    if (lua_isboolean(vm, -1)) {
        lua_pushnil(vm);
        return 1;
    }
    lua_pop(vm, 1);

    std::size_t length{};
    const auto* name = checkName(vm, count, &length);
    NativeComponentRef ref{name, length};
    const NativeType* type{};
    bool found = view.resolveComponent && view.resolveComponent(view.context, &ref, &type, false) && type;
    if (found) newHandle(vm, context, &ref);
    else {
        auto script = pushScript(vm, *context, name);
        found = script == Lookup::Ready;
        if (!found) lua_pushnil(vm);
        if (script == Lookup::Unavailable) return 1;
    }
    if (found || (cache.misses < 16 && length <= 256)) {
        lua_pushvalue(vm, count);
        if (found) lua_pushvalue(vm, -2);
        else {
            ++cache.misses;
            lua_pushboolean(vm, 0);
        }
        lua_rawset(vm, table);
    }
    return 1;
}

enum class Command { Add, Remove, Has };

int changeComponent(lua_State* vm) {
    const auto count = lua_gettop(vm);
    if (count != 1 && !(count == 2 && lua_rawequal(vm, 1, lua_upvalueindex(2))))
        return luaL_error(vm, "expected a component name");
    const auto* name = checkName(vm, count);
    auto& context = *static_cast<Context*>(lua_touserdata(vm, lua_upvalueindex(1)));
    const auto command = static_cast<Command>(lua_tointeger(vm, lua_upvalueindex(4)));
    auto& view = context.view;
    if (command != Command::Has) {
        const char* error = !view.changeComponent || context.restoring ? "component editing unavailable" :
            view.changeComponent(view.context, name, command == Command::Add, &view.componentRevision);
        if (error) {
            lua_pushnil(vm);
            lua_pushstring(vm, error);
            return 2;
        }
        context.object->native.componentRevision = view.componentRevision;
        if (command == Command::Remove) {
            lua_pushboolean(vm, 1);
            return 1;
        }
    }
    lua_pushvalue(vm, lua_upvalueindex(3));
    lua_pushvalue(vm, count);
    lua_call(vm, 1, 1);
    if (command == Command::Has) lua_pushboolean(vm, !lua_isnil(vm, -1));
    return 1;
}

struct Target {
    Context* context;
    const NativeType* type{};
    void* object{};
    Handle* receiver{};
    bool engine{};
    bool core{};
    bool asset{};
};

std::size_t moduleCount(const NativeView& view, bool engine) {
    return engine ? view.serviceCount : view.moduleCount;
}

const NativeExports& exports(const NativeView& view, bool engine, std::size_t index) {
    return engine ? view.services[index].api->exports : view.modules[index];
}

Target resolve(lua_State* vm, bool write) {
    auto* handle = checkHandle(vm);
    Target target{handle->context, handle->type, handle->object, handle};
    if (handle->component) {
        if (!target.context->object || handle->objectId != target.context->object->id)
            luaL_error(vm, "component belongs to a different object");
        const auto& view = target.context->view;
        if (view.resolveMember)
            target.object = view.resolveMember(view.context, handle->component, &target.type, write, &target.context->transform);
        else if (view.resolveComponent)
            target.object = view.resolveComponent(view.context, handle->component, &target.type, write);
        if (!target.object || !target.type)
            luaL_error(vm, "component '%s' is no longer available", handle->component->name);
    } else if (!target.object || !target.type) luaL_error(vm, "released C++ object");
    return target;
}

NativeValue argument(lua_State* vm, int index) {
    NativeValue value;
    switch (lua_type(vm, index)) {
    case LUA_TBOOLEAN:
        value.kind = NativeKind::Boolean;
        value.boolean = lua_toboolean(vm, index) != 0;
        break;
    case LUA_TNUMBER: {
        const double n = lua_tonumber(vm, index);
        if (!std::isfinite(n)) return {};
        if (std::abs(n) <= exactInteger && std::trunc(n) == n) {
            value.kind = NativeKind::Integer;
            value.integer = static_cast<std::int64_t>(n);
        } else {
            value.kind = NativeKind::Number;
            value.number = n;
        }
        break;
    }
    case LUA_TSTRING:
        value.kind = NativeKind::String;
        value.text = lua_tolstring(vm, index, &value.length);
        break;
    default: return {};
    }
    return value;
}

}

int pushValue(lua_State* vm, const NativeValue& value) {
    switch (value.kind) {
    case NativeKind::Void: return 0;
    case NativeKind::Boolean: lua_pushboolean(vm, value.boolean); break;
    case NativeKind::Integer:
        if (value.integer < -exactInteger || value.integer > exactInteger)
            return luaL_error(vm, "C++ integer outside Lua's exact range");
        lua_pushnumber(vm, static_cast<lua_Number>(value.integer));
        break;
    case NativeKind::Number:
        if (!std::isfinite(value.number)) return luaL_error(vm, "non-finite C++ number");
        lua_pushnumber(vm, value.number);
        break;
    case NativeKind::String:
    case NativeKind::Error:
    case NativeKind::Failure:
        if (!value.text && value.length) return luaL_error(vm, "invalid C++ string");
        if (value.kind == NativeKind::Failure) lua_pushnil(vm);
        lua_pushlstring(vm, value.text ? value.text : "", value.length);
        if (value.kind == NativeKind::Error) return lua_error(vm);
        if (value.kind == NativeKind::Failure) return 2;
        break;
    default: return luaL_error(vm, "unsupported C++ value");
    }
    return 1;
}

namespace {
NativeOp operation(NativeOp op) {
    switch (op) {
    case NativeOp::CheckedFunction: return NativeOp::Function;
    case NativeOp::CheckedMethod: return NativeOp::Method;
    case NativeOp::CheckedStatic: return NativeOp::Static;
    default: return op;
    }
}

struct Overloads {
    const NativeFunction* best{};
    int cost{};
    bool ambiguous{};
    bool checked{};
    bool invalid{};

    void consider(const NativeFunction* functions, std::size_t size, NativeOp op,
                  const char* name, const NativeValue* args, std::size_t count) {
        for (std::size_t i = 0; i < size; ++i) {
            const auto& f = functions[i];
            if (operation(f.op) != op || std::strcmp(f.name, name)) continue;
            checked |= f.op != op;
            if (invalid || f.arity != count) continue;
            const int score = f.score(args);
            if (score < 0) continue;
            if (!best || score < cost) {
                best = &f;
                cost = score;
                ambiguous = false;
            } else if (score == cost) ambiguous = true;
        }
    }
};

struct Delivery {
    Target target;
    const NativeFunction* function;
    NativeValue value{};
};

int deliver(lua_State* vm) {
    luaL_checktype(vm, 1, LUA_TLIGHTUSERDATA);
    auto& output = *static_cast<Delivery*>(lua_touserdata(vm, 1));
    auto& value = output.value;
    const auto& target = output.target;
    const bool returned = value.kind == NativeKind::Returned;
    if (!returned && value.kind != NativeKind::Object) return pushValue(vm, value);
    if (!value.object || !value.release) return luaL_error(vm, "missing C++ object allocation");

    NativeObject object{target.type, value.object};
    if (returned) object = *static_cast<const NativeObject*>(value.object);
    else if (output.function->op != NativeOp::Constructor)
        return luaL_error(vm, "missing C++ result type");
    if (!object.type || !object.instance || !object.type->name ||
        (object.type->functionCount && !object.type->functions))
        return luaL_error(vm, "invalid C++ object");

    auto* handle = newHandle(vm, target.context);
    if (target.receiver && !target.receiver->component) {
        handle->library = target.receiver->library;
        if (handle->library) ++handle->library->references;
    } else {
        const auto& view = target.context->view;
        NativeLease lease{};
        if (target.type && view.pin) lease = view.pin(view.context, target.type);
        else if (!target.type && view.pinFunction) lease = view.pinFunction(view.context, output.function);
        if (!lease.release) return luaL_error(vm, "cannot pin C++ type '%s'", object.type->name);
        if (lease.token) {
            handle->library = new (std::nothrow) Library{lease};
            if (!handle->library) {
                lease.release(lease.token);
                return luaL_error(vm, "cannot allocate C++ object lease");
            }
        }
    }
    handle->bound = returned;
    handle->service = returned && ((target.engine && !target.core) ||
                                   (target.receiver && target.receiver->service));
    handle->type = object.type;
    handle->object = object.instance;
    handle->owner = value.object;
    handle->destroy = value.release;
    value.release = nullptr;
    return 1;
}

int invoke(lua_State* vm, Target target, NativeOp op, const char* name, int first) {
    const int supplied = lua_gettop(vm) - first + 1;
    if (supplied < 0) return luaL_error(vm, "missing arguments for '%s'", name);
    const auto count = static_cast<std::size_t>(supplied);
    luaL_checkstack(vm, 6, "C++ call");
    NativeValue local[8];
    auto* args = local;
    if (count > 8)
        args = new (lua_newuserdata(vm, sizeof(NativeValue) * count)) NativeValue[count];
    Overloads overloads;
    for (int i = 0; i < supplied; ++i) {
        args[i] = argument(vm, first + i);
        overloads.invalid |= args[i].kind == NativeKind::Void;
    }

    const auto& view = target.context->view;
    const NativeService* service = nullptr;
    if (target.type) {
        overloads.consider(target.type->functions, target.type->functionCount, op, name, args, count);
    } else {
        for (std::size_t i = 0; i < moduleCount(view, target.engine); ++i) {
            const auto& module = exports(view, target.engine, i);
            overloads.consider(module.functions, module.functionCount, op, name, args, count);
            if (overloads.best) {
                if (target.engine) {
                    service = &view.services[i];
                    target.core = i == 0;
                }
                break;
            }
        }
    }
    if (!overloads.best || overloads.ambiguous) {
        const char* reason = overloads.ambiguous ? "ambiguous" : "no matching";
        if (!overloads.checked) return luaL_error(vm, "%s C++ overload for '%s'", reason, name);
        lua_pushnil(vm);
        lua_pushfstring(vm, "%s C++ overload for '%s'", reason, name);
        return 2;
    }

    const int top = lua_gettop(vm);
    Delivery output{target, overloads.best};
    auto& result = output.value;
    lua_pushlightuserdata(vm, &copyKey);
    lua_rawget(vm, LUA_REGISTRYINDEX);
    lua_pushlightuserdata(vm, &output);
    {
        std::unique_lock lock(target.context->nativeCalls, std::defer_lock);
        const bool shared = target.asset || op == NativeOp::Function || (!target.core && op == NativeOp::Static) ||
                            (target.receiver && target.receiver->service);
        const bool concurrent = overloads.best->concurrency == NativeConcurrency::Concurrent ||
                                (service && service->concurrency == NativeConcurrency::Concurrent);
        if (shared && !concurrent) lock.lock();
        if (service) {
            auto context = service->context;
            result = overloads.best->invoke(&context, args);
        } else result = overloads.best->invoke(target.object, args);
    }
    if (op == NativeOp::Constructor && result.kind != NativeKind::Object && result.kind != NativeKind::Error) {
        if (result.release) result.release(result.object);
        return luaL_error(vm, "invalid C++ constructor result");
    }
    if (result.release) {
        const int status = lua_pcall(vm, 1, LUA_MULTRET, 0);
        if (result.release) result.release(result.object);
        if (status) return lua_error(vm);
        return lua_gettop(vm) - top;
    }
    lua_pop(vm, 2);
    return pushValue(vm, result);
}

int method(lua_State* vm) {
    const auto target = resolve(vm, true);
    if (std::strcmp(target.type->name, lua_tostring(vm, lua_upvalueindex(1))))
        return luaL_error(vm, "incorrect C++ method receiver");
    return invoke(vm, target, NativeOp::Method, lua_tostring(vm, lua_upvalueindex(2)), 2);
}

}

int invokeAsset(lua_State* vm, Context& context, const NativeType& type, const void* data, const char* name) {
    Target target{.context = &context, .type = &type, .object = const_cast<void*>(data), .asset = true};
    return invoke(vm, target, NativeOp::Method, name, 2);
}

int pushMethod(lua_State* vm, const char* type, int (*callback)(lua_State*)) {
    lua_getfield(vm, lua_upvalueindex(1), type);
    if (lua_isnil(vm, -1)) {
        lua_pop(vm, 1);
        lua_newtable(vm);
        lua_pushvalue(vm, -1);
        lua_setfield(vm, lua_upvalueindex(1), type);
    }
    lua_pushvalue(vm, 2);
    lua_rawget(vm, -2);
    if (lua_isnil(vm, -1)) {
        lua_pop(vm, 1);
        lua_pushstring(vm, type);
        lua_pushvalue(vm, 2);
        lua_pushcclosure(vm, callback, 2);
        lua_pushvalue(vm, 2);
        lua_pushvalue(vm, -2);
        lua_rawset(vm, -4);
    }
    return 1;
}

namespace {
int index(lua_State* vm) {
    const char* name = checkName(vm, 2);
    const auto target = resolve(vm, false);
    for (std::size_t i = 0; i < target.type->functionCount; ++i) {
        const auto& f = target.type->functions[i];
        if (std::strcmp(f.name, name)) continue;
        if (f.op == NativeOp::Get) return invoke(vm, target, f.op, name, 3);
        if (operation(f.op) == NativeOp::Method) {
            if (!target.receiver->bound && !target.receiver->component)
                return pushMethod(vm, target.type->name, method);
            lua_getfenv(vm, 1);
            if (lua_rawequal(vm, -1, LUA_GLOBALSINDEX)) {
                lua_pop(vm, 1);
                lua_newtable(vm);
                lua_pushvalue(vm, -1);
                lua_setfenv(vm, 1);
            }
            lua_pushvalue(vm, 2);
            lua_rawget(vm, -2);
            if (lua_isfunction(vm, -1)) return 1;
            lua_pop(vm, 1);
            lua_pushvalue(vm, 1);
            lua_pushvalue(vm, 2);
            lua_pushcclosure(vm, [](lua_State* state) {
                if (!lua_gettop(state) || !lua_rawequal(state, 1, lua_upvalueindex(1))) {
                    lua_pushvalue(state, lua_upvalueindex(1));
                    lua_insert(state, 1);
                }
                const auto receiver = resolve(state, true);
                return invoke(state, receiver, NativeOp::Method, lua_tostring(state, lua_upvalueindex(2)), 2);
            }, 2);
            lua_pushvalue(vm, 2);
            lua_pushvalue(vm, -2);
            lua_rawset(vm, -4);
            return 1;
        }
    }
    if (target.type->script && target.receiver->component) {
        auto& context = *target.context;
        if (context.machine->pushComponentMember(*target.type->script, name)) {
            if (lua_isfunction(vm, -1) || !context.view.property) return 1;
            const auto value = context.view.property(context.view.context, *target.receiver->component,
                                                     name, argument(vm, -1), false);
            return pushValue(vm, value);
        }
        const std::string_view key(name);
        if (key == "getComponent" || key == "hasComponent" || key == "addComponent" || key == "removeComponent") {
            lua_newtable(vm);
            install(vm, context, context.transform);
            lua_getfield(vm, -1, name);
            lua_pushvalue(vm, 1);
            lua_pushcclosure(vm, [](lua_State* state) {
                if (lua_rawequal(state, 1, lua_upvalueindex(2))) lua_remove(state, 1);
                const int args = lua_gettop(state);
                lua_pushvalue(state, lua_upvalueindex(1));
                lua_insert(state, 1);
                lua_call(state, args, LUA_MULTRET);
                return lua_gettop(state);
            }, 2);
            return 1;
        }
    }
    lua_pushnil(vm);
    return 1;
}

void pushCall(lua_State* vm, Context& context, bool engine, NativeOp op, const char* type,
              const char* name, int first = 1) {
    lua_pushlightuserdata(vm, &context);
    lua_pushinteger(vm, static_cast<int>(op));
    lua_pushstring(vm, type);
    lua_pushstring(vm, name);
    lua_pushinteger(vm, first);
    lua_pushboolean(vm, engine);
    lua_pushcclosure(vm, [](lua_State* state) {
        Target target{static_cast<Context*>(lua_touserdata(state, lua_upvalueindex(1)))};
        target.engine = lua_toboolean(state, lua_upvalueindex(6));
        const auto& view = target.context->view;
        if (const auto* owner = lua_tostring(state, lua_upvalueindex(3))) {
            for (std::size_t i = 0; i < moduleCount(view, target.engine); ++i) {
                const auto& module = exports(view, target.engine, i);
                for (std::size_t j = 0; j < module.typeCount; ++j) {
                    if (std::strcmp(module.types[j].name, owner)) continue;
                    if (target.type) return luaL_error(state, "ambiguous C++ type '%s'", owner);
                    target.type = &module.types[j];
                    target.core = target.engine && i == 0;
                }
            }
            if (!target.type) return luaL_error(state, "unavailable C++ type '%s'", owner);
        }
        return invoke(state, target, static_cast<NativeOp>(lua_tointeger(state, lua_upvalueindex(2))),
                      lua_tostring(state, lua_upvalueindex(4)),
                      static_cast<int>(lua_tointeger(state, lua_upvalueindex(5))));
    }, 6);
}

void openTable(lua_State* vm, int root, std::string_view path) {
    lua_pushvalue(vm, root);
    while (!path.empty()) {
        const auto dot = path.find('.');
        const auto part = path.substr(0, dot);
        lua_pushlstring(vm, part.data(), part.size());
        lua_rawget(vm, -2);
        if (lua_isnil(vm, -1)) {
            lua_pop(vm, 1);
            lua_newtable(vm);
            lua_pushlstring(vm, part.data(), part.size());
            lua_pushvalue(vm, -2);
            lua_rawset(vm, -4);
        } else if (!lua_istable(vm, -1)) luaL_error(vm, "conflicting C++ namespace");
        lua_remove(vm, -2);
        if (dot == path.npos) break;
        path.remove_prefix(dot + 1);
    }
}

const char* openParent(lua_State* vm, int root, const char* name) {
    const auto* dot = std::strrchr(name, '.');
    openTable(vm, root, {name, dot ? static_cast<std::size_t>(dot - name) : 0});
    return dot ? dot + 1 : name;
}

void addType(lua_State* vm, Context& context, bool engine, int root, const NativeType& type) {
    openTable(vm, root, type.name);
    bool constructor = false;
    for (std::size_t i = 0; i < type.functionCount; ++i) {
        const auto& f = type.functions[i];
        if (f.op == NativeOp::Constructor) constructor = true;
        if (operation(f.op) == NativeOp::Static) {
            pushCall(vm, context, engine, NativeOp::Static, type.name, f.name);
            lua_setfield(vm, -2, f.name);
        }
    }
    if (constructor) {
        pushCall(vm, context, engine, NativeOp::Constructor, type.name, "new");
        lua_setfield(vm, -2, "new");
        lua_newtable(vm);
        pushCall(vm, context, engine, NativeOp::Constructor, type.name, "new", 2);
        lua_setfield(vm, -2, "__call");
        lua_setmetatable(vm, -2);
    }
    lua_pop(vm, 1);
}

void publish(lua_State* vm, Context& context, bool engine) {
    const auto& view = context.view;
    lua_newtable(vm);
    const int root = lua_gettop(vm);
    for (std::size_t i = 0; i < moduleCount(view, engine); ++i) {
        const auto& module = exports(view, engine, i);
        for (std::size_t j = 0; j < module.typeCount; ++j) addType(vm, context, engine, root, module.types[j]);
        for (std::size_t j = 0; j < module.functionCount; ++j) {
            const auto& f = module.functions[j];
            const auto* field = openParent(vm, root, f.name);
            pushCall(vm, context, engine, NativeOp::Function, nullptr, f.name);
            lua_setfield(vm, -2, field);
            lua_pop(vm, 1);
        }
        for (std::size_t j = 0; j < module.constantCount; ++j) {
            const auto& constant = module.constants[j];
            const auto* field = openParent(vm, root, constant.name);
            if (!pushValue(vm, constant.value)) luaL_error(vm, "empty C++ constant '%s'", field);
            lua_setfield(vm, -2, field);
            lua_pop(vm, 1);
        }
    }
    if (engine) {
        lua_pushliteral(vm, "engine");
        lua_pushvalue(vm, root);
        lua_rawset(vm, LUA_GLOBALSINDEX);
        lua_pushliteral(vm, "Key");
        lua_getfield(vm, root, "Key");
        lua_rawset(vm, LUA_GLOBALSINDEX);
    }
    lua_pushstring(vm, engine ? "Engine" : "cpp");
    lua_insert(vm, -2);
    lua_rawset(vm, LUA_GLOBALSINDEX);
}

}

void refresh(lua_State* vm, Context& context) {
    const auto& view = context.view;
    lua_pushlightuserdata(vm, &revisionKey);
    lua_rawget(vm, LUA_REGISTRYINDEX);
    const bool current = lua_type(vm, -1) == LUA_TUSERDATA && lua_objlen(vm, -1) == sizeof(view.revision)
        && *static_cast<const std::uint64_t*>(lua_touserdata(vm, -1)) == view.revision;
    lua_pop(vm, 1);
    if (current) return;

    publish(vm, context, false);
    publish(vm, context, true);
    lua_pushlightuserdata(vm, &revisionKey);
    new (lua_newuserdata(vm, sizeof(std::uint64_t))) std::uint64_t(view.revision);
    lua_rawset(vm, LUA_REGISTRYINDEX);
}

static void ensureMetatable(lua_State* vm) {
    if (luaL_newmetatable(vm, metatable)) {
        lua_pushlightuserdata(vm, &copyKey);
        lua_pushcfunction(vm, deliver);
        lua_rawset(vm, LUA_REGISTRYINDEX);

        lua_newtable(vm);
        lua_pushcclosure(vm, index, 1);
        lua_setfield(vm, -2, "__index");
        lua_pushcfunction(vm, [](lua_State* state) {
            const auto* name = checkName(state, 2);
            auto target = resolve(state, true);
            auto& ctx = *target.context;
            if (target.type->script && target.receiver->component && ctx.view.property) {
                bool native = false;
                for (std::size_t i = 0; i < target.type->functionCount; ++i)
                    if (!std::strcmp(target.type->functions[i].name, name)) { native = true; break; }
                if (!native && ctx.machine->pushComponentMember(*target.type->script, name)) {
                    const bool valid = !lua_isfunction(state, -1) && lua_type(state, -1) == lua_type(state, 3);
                    lua_pop(state, 1);
                    if (!valid || ctx.view.property(ctx.view.context, *target.receiver->component, name,
                                                   argument(state, 3), true).kind == NativeKind::Void)
                        return luaL_error(state, "invalid field assignment to '%s'", name);
                    return 0;
                }
            }
            return invoke(state, target, NativeOp::Set, name, 3);
        });
        lua_setfield(vm, -2, "__newindex");
        lua_pushcfunction(vm, [](lua_State* state) {
            checkHandle(state)->release();
            return 0;
        });
        lua_setfield(vm, -2, "__gc");
        lua_pushliteral(vm, "C++ object");
        lua_setfield(vm, -2, "__metatable");
    }
    lua_pop(vm, 1);
}

void install(lua_State* vm, Context& context, Transform& transform) {
    ensureMetatable(vm);
    lua_pushlightuserdata(vm, &context);
    lua_pushvalue(vm, -2);
    pushTransform(vm, transform);
    lua_pushliteral(vm, "Transform");
    new (lua_newuserdata(vm, sizeof(ComponentCache))) ComponentCache{};
    lua_pushnil(vm);
    lua_pushcclosure(vm, getComponent, 6);
    lua_setfield(vm, -2, "getComponent");
    auto bind = [&](const char* name, Command command) {
        lua_pushlightuserdata(vm, &context);
        lua_pushvalue(vm, -2);
        lua_getfield(vm, -1, "getComponent");
        lua_pushinteger(vm, static_cast<int>(command));
        lua_pushcclosure(vm, changeComponent, 4);
        lua_setfield(vm, -2, name);
    };
    bind("addComponent", Command::Add);
    bind("removeComponent", Command::Remove);
    bind("hasComponent", Command::Has);
    refresh(vm, context);
}

void dispatchComponent(void* state, Object& object, const NativeType& type, Event event, float dt) noexcept {
    auto& pool = *static_cast<VmPool*>(state);
    auto* machine = pool.componentMachine(object.groupIndex);
    if (!machine) {
        pool.services().report("Cannot acquire Lua component VM");
        return;
    }
    auto& context = machine->context;
    context.object = &object;
    context.transform = *object.transform;
    context.view = object.native;
    struct Call {
        Context& context;
        const NativeType& type;
        Event event;
        float dt;
    } call{context, type, event, dt};
    auto invoke = [](lua_State* vm) {
        auto& [ctx, type, event, dt] = *static_cast<Call*>(lua_touserdata(vm, 1));
        refresh(vm, ctx);
        if (!ctx.machine->pushComponentMember(*type.script, LuaLifecycle::names[static_cast<unsigned>(event)]))
            return 0;
        ensureMetatable(vm);
        NativeComponentRef ref{type.name, std::strlen(type.name)};
        newHandle(vm, &ctx, &ref);
        lua_call(vm, 1 + LuaLifecycle::arguments(vm, event, dt), 0);
        return 0;
    };
    const bool success = lua_cpcall(machine->state, invoke, &call) == 0;
    if (success) *object.transform = context.transform;
    else {
        const auto* error = lua_tostring(machine->state, -1);
        pool.services().report(error ? error : "Lua component callback failed");
        lua_pop(machine->state, 1);
    }
    if (!success || event == Event::Update)
        machine->finishDefinition(*type.script, success);
    if (context.view.finish) context.view.finish(context.view.context, success);
    context.view = {};
    context.object = nullptr;
}

}
