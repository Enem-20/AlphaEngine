#include "core/World.hpp"
#include <Alpha/Engine/detail/SettingsHints.hpp>

#include <cstring>
#include <fstream>
#include <limits>
#include <new>
#include <span>

namespace Alpha::Engine::detail {
namespace {

#if ALPHA_DOCUMENT_FORMATS
consteval const char* coreSettingsHints() {
    std::string record(settingsHintTag);
    static constexpr auto members = binary::reflectedMembers<GameSettings>();
    template for (constexpr auto member : members) {
        using Field = [:std::meta::type_of(member):];
        record += "---@field ";
        record += std::meta::identifier_of(member);
        record += ' ';
        record += settingsType<Field>();
        record += '\n';
    }
    record += "---@field apply fun(): boolean?, string?\n";
    return std::define_static_string(record);
}
#endif

bool remember(ObjectState& state, Data& data) {
    for (const auto& edit : state.edits)
        if (edit.data == data.value.get()) return true;
    ComponentEdit edit{};
    if (!edit.capture(data)) return false;
    state.edits.push_back(std::move(edit));
    return true;
}

bool remember(ObjectState& state, Instance& instance, Transform* transform) {
    if (!transform) return false;
    for (const auto& edit : state.edits)
        if (!edit.data && edit.script == &instance) return true;
    if (!instance.hasStorage) {
        auto* storage = instance.script->allocate(instance.script);
        if (!storage) return false;
        instance.storage = storage;
        instance.hasStorage = true;
    }
    auto view = state.view();
    view.transform = transform;
    view.getData = [](void* context, const char* name, std::size_t size, std::size_t align) noexcept -> void* {
        auto& object = *static_cast<ObjectState*>(context);
        auto* value = object.getData(name, size, align);
        return value && remember(object, *object.lowerBound(name)) ? value : nullptr;
    };
    instance.binding()->begin(instance.storage, instance.state, view);
    ComponentEdit edit{};
    edit.script = &instance;
    state.edits.push_back(std::move(edit));
    return true;
}

void finish(void* context, bool commit) noexcept {
    auto& edits = static_cast<ObjectState*>(context)->edits;
    for (auto it = edits.rbegin(); it != edits.rend(); ++it) {
        auto& edit = *it;
        if (!edit.data) {
            auto& instance = *edit.script;
            instance.binding()->finish(instance.storage, instance.state, commit);
        } else if (!commit) edit.restore();
    }
    edits.clear();
    static_cast<ObjectState*>(context)->finishChanges(commit);
}

const NativeScript* findScript(const World& world, const Behaviour* behaviour) noexcept {
    for (const auto& [_, plugin] : world.modules.entries()) {
        const auto& api = *plugin->api;
        if (!api.nativeScripts) continue;
        for (std::size_t i = 0; i < api.behaviourCount; ++i) {
            if (&api.behaviours[i] != behaviour) continue;
            const auto& script = api.nativeScripts[i];
            return script.begin ? &script : nullptr;
        }
    }
    return nullptr;
}

constexpr auto missing = std::numeric_limits<std::size_t>::max();

std::size_t findComponent(ObjectState& state, std::string_view target) noexcept {
    auto match = missing;
    bool ambiguous = false;
    for (std::size_t i = 0; i < state.components.size(); ++i) {
        if (state.components[i].retired || state.components[i].removing) continue;
        const auto& [key, codec] = *state.components[i].descriptor;
        if (!codec.native) continue;
        if (key == target) return i;
        if (!ambiguous && target == codec.native->name) {
            ambiguous = match != missing;
            match = i;
        }
    }
    if (ambiguous) return missing;
    if (match != missing) return match;
    for (std::size_t i = 0; i < state.behaviours.size(); ++i) {
        const auto& b = *state.behaviours[i];
        if (!b.instance || b.type != target ||
            (!b.enabled && !b.restoringState && !b.instance->awake)) continue;
        auto& instance = *b.instance;
        if (!instance.binding()) instance.script = findScript(state.world, instance.api);
        if (!instance.binding()) continue;
        if (match != missing) return missing;
        match = state.components.size() + i;
    }
    return match;
}

#if ALPHA_DOCUMENT_FORMATS
NativeValue property(void* context, const NativeComponentRef& ref, const char* name, NativeValue value, bool write) noexcept {
    auto& object = *static_cast<ObjectState*>(context);
    if (ref.revision != object.componentRevision() || ref.index >= object.components.size()) return {};
    auto& data = object.components[ref.index];
    if (!data.script()) return {};
    if (write) {
        if (!object.simulating) return {};
        if (!data.extensions) data.extensions = std::make_unique<Data::Extensions>();
        auto& pending = data.extensions->changes;
        switch (value.kind) {
        case NativeKind::Boolean: pending[name] = value.boolean; break;
        case NativeKind::Number: pending[name] = value.number; break;
        case NativeKind::Integer: pending[name] = static_cast<double>(value.integer); break;
        case NativeKind::String: pending[name] = std::string(value.text, value.length); break;
        default: return {};
        }
        object.patching = true;
        return value;
    }
    if (!data.extensions) return value;
    for (auto* fields : {&data.extensions->changes, &data.extensions->fields}) {
        auto it = fields->find(name);
        if (it == fields->end()) continue;
        const auto& item = it->second;
        if (auto* n = item.getIf<double>()) return {.kind = NativeKind::Number, .number = *n};
        if (auto* i = item.getIf<std::int64_t>()) return {.kind = NativeKind::Integer, .integer = *i};
        if (auto* b = item.getIf<bool>()) return {.kind = NativeKind::Boolean, .boolean = *b};
        if (auto* s = item.getIf<std::string>())
            return {.kind = NativeKind::String, .text = s->data(), .length = s->size()};
    }
    return value;
}
#else
constexpr auto property = nullptr;
#endif

const char* changeComponent(void* context, const char* name, bool add, std::uint64_t* revision) noexcept {
    auto& state = *static_cast<ObjectState*>(context);
    if (!state.simulating) return "components can only change during simulation";
    if (std::string_view(name) == "Transform") return "Transform is permanent";
    if (add) {
        const auto& codecs = state.world.codecs;
        auto found = codecs.find(name);
        if (found == codecs.end()) {
            for (auto it = codecs.begin(); it != codecs.end(); ++it) {
                if (!it->second.native || std::strcmp(it->second.native->name, name)) continue;
                if (found != codecs.end()) return "ambiguous component type";
                found = it;
            }
        }
        if (found == codecs.end()) return "unknown component type";
        const auto& codec = found->second;
        if (!codec.native || !codec.create) return "component has no script constructor";
        auto it = state.lowerBound(found->first);
        if (it != state.components.end() && it->descriptor == &*found)
            return "component already present or awaiting removal";
        Data::Storage value(codec.create(), codec.destroy);
        if (!value) return "component allocation failed";
        it = state.components.insert(it, Data{&*found, std::move(value)});
        it->added = true;
        if (it->script()) ++state.scripted;
    } else {
        const auto index = findComponent(state, name);
        if (index >= state.components.size()) return "missing or non-removable component";
        state.components[index].removing = true;
    }
    state.changing = true;
    state.world.scene.invalidateMembership();
    ++state.compositionRevision;
    *revision = state.componentRevision();
    return nullptr;
}

void* resolveMember(void* context, NativeComponentRef* ref, const NativeType** type,
                    bool write, Transform* transform) noexcept {
    if (!ref || !ref->name || !type) return nullptr;
    auto& state = *static_cast<ObjectState*>(context);
    const auto revision = state.componentRevision();
    if (ref->revision != revision) {
        ref->index = findComponent(state, {ref->name, ref->length});
        ref->revision = revision;
    }
    if (ref->index >= state.components.size()) {
        const auto slot = ref->index - state.components.size();
        if (slot >= state.behaviours.size()) return nullptr;
        auto* instance = state.behaviours[slot]->instance.get();
        if (!instance || !instance->binding() || (write && !remember(state, *instance, transform))) return nullptr;
        *type = &instance->binding()->type;
        return instance->state;
    }
    auto& data = state.components[ref->index];
    if (data.removing || data.retired) return nullptr;
    const auto* native = data.descriptor->second.native;
    if (!native || (write && !remember(state, data))) return nullptr;
    *type = native;
    return data.value.get();
}

void* resolveComponent(void* context, NativeComponentRef* ref, const NativeType** type, bool write) noexcept {
    return resolveMember(context, ref, type, write, nullptr);
}

void* component(void* context, const char* name, const NativeType** type, bool write) noexcept {
    if (!name) return nullptr;
    NativeComponentRef ref{name, std::strlen(name)};
    return resolveComponent(context, &ref, type, write);
}

template<class Symbol>
NativeLease pin(void* context, const Symbol* symbol) noexcept {
    const auto& object = *static_cast<ObjectState*>(context);
    const auto& world = object.world;
    if constexpr (std::is_same_v<Symbol, NativeType>) {
        for (const auto& data : object.components)
            if (data.descriptor->second.native == symbol) return {nullptr, [](void*) noexcept {}};
    }
    auto owns = [symbol](const NativeExports* exports) {
        if (!exports) return false;
        if constexpr (std::is_same_v<Symbol, NativeFunction>) {
            for (const auto& fn : std::span(exports->functions, exports->functionCount))
                if (&fn == symbol) return true;
        }
        for (const auto& type : std::span(exports->types, exports->typeCount)) {
            if constexpr (std::is_same_v<Symbol, NativeType>) {
                if (&type == symbol) return true;
            } else {
                for (const auto& fn : std::span(type.functions, type.functionCount))
                    if (&fn == symbol) return true;
            }
        }
        return false;
    };
    if (auto* core = coreApi(); core && owns(&core->exports)) return {nullptr, [](void*) noexcept {}};
    for (const auto& [_, plugin] : world.modules.entries()) {
        auto* api = plugin->api;
        bool script = false;
        if constexpr (std::is_same_v<Symbol, NativeType>) {
            if (api->nativeScripts)
                for (std::size_t i = 0; i < api->behaviourCount; ++i)
                    if (&api->nativeScripts[i].type == symbol) { script = true; break; }
        }
        if (script || owns(api->bindings) || (api->engine && owns(&api->engine->exports))) {
            using Reference = std::shared_ptr<Library>;
            auto* reference = new(std::nothrow) Reference(plugin->library);
            if (!reference) return {};
            return {reference, [](void* value) noexcept { delete static_cast<Reference*>(value); }};
        }
    }
    return {};
}

bool valid(const NativeFunction& fn) {
    return fn.name && *fn.name && fn.score && fn.invoke && fn.op <= NativeOp::CheckedFunction &&
           fn.concurrency <= NativeConcurrency::Concurrent;
}

}

std::uint64_t ObjectState::componentRevision() const noexcept {
    return world.bindings.bindingRevision + compositionRevision;
}

NativeView ObjectState::bindings() noexcept {
    return {world.bindings.nativeModules.data(), world.bindings.nativeModules.size(), world.bindings.bindingRevision,
            this, component, pin<NativeType>, finish, world.bindings.services.data(), world.bindings.services.size(),
            pin<NativeFunction>, componentRevision(), resolveComponent, resolveMember, property, changeComponent};
}

Status BindingRegistry::check(const Module& incoming) const {
    if (incoming.nativeScripts) {
        for (std::size_t i = 0; i < incoming.behaviourCount; ++i) {
            const auto& script = incoming.nativeScripts[i];
            if (!script.begin && !script.finish && !script.allocate && !script.release && !script.type.name) continue;
            const auto& type = script.type;
            if (!script.allocate || !script.release || !script.begin || !script.finish || !type.name ||
                std::string_view(type.name) != incoming.behaviours[i].type ||
                (type.functionCount && !type.functions)) return fail("Invalid script API");
            for (const auto& fn : std::span(type.functions, type.functionCount))
                if (!valid(fn)) return fail("Invalid script member");
        }
    }
    if (!incoming.bindings && !incoming.engine) return {};
    enum class Symbol { Namespace, Value, Function };
    struct Entry { Symbol kind; const Module* owner; };
    std::map<std::string_view, Entry> names;
    auto publish = [&](const Module& api, const char* name, Symbol kind) -> Status {
        if (!name || !*name) return fail("Empty native export name");
        const std::string_view path(name);
        for (auto pos = path.find('.'); pos != path.npos; pos = path.find('.', pos + 1)) {
            if (!pos || pos + 1 == path.size() || path[pos + 1] == '.')
                return fail(std::string("Invalid native export path: ") + name);
            const auto [it, _] = names.try_emplace(path.substr(0, pos), Symbol::Namespace, &api);
            if (it->second.kind != Symbol::Namespace)
                return fail(std::string("Native namespace conflict: ") + name);
        }
        const auto [it, inserted] = names.try_emplace(path, kind, &api);
        if (!inserted && !(kind == Symbol::Function && it->second.kind == kind && it->second.owner == &api))
            return fail(std::string("Duplicate native export: ") + name);
        return {};
    };
    auto add = [&](const Module& api, const NativeExports& b) -> Status {
        if ((b.typeCount && !b.types) || (b.functionCount && !b.functions) ||
            (b.constantCount && !b.constants)) return fail("Missing native export table");
        for (const auto& type : std::span(b.types, b.typeCount)) {
            if (auto result = publish(api, type.name, Symbol::Value); !result) return result;
            if (type.functionCount && !type.functions) return fail("Missing native method table");
            for (const auto& fn : std::span(type.functions, type.functionCount))
                if (!valid(fn) || fn.op == NativeOp::Function || fn.op == NativeOp::CheckedFunction)
                    return fail("Invalid native member");
        }
        for (const auto& fn : std::span(b.functions, b.functionCount)) {
            if (!valid(fn) || (fn.op != NativeOp::Function && fn.op != NativeOp::CheckedFunction))
                return fail("Invalid native function");
            if (auto result = publish(api, fn.name, Symbol::Function); !result) return result;
        }
        for (const auto& c : std::span(b.constants, b.constantCount)) {
            if (c.value.release || c.value.kind == NativeKind::Void || c.value.kind >= NativeKind::Object ||
                (c.value.kind == NativeKind::String && !c.value.text))
                return fail("Invalid native constant");
            if (auto result = publish(api, c.name, Symbol::Value); !result) return result;
        }
        return {};
    };
    if (incoming.bindings) {
        for (const auto& [key, plugin] : modules.entries())
            if (key != incoming.name && plugin->api->bindings)
                if (auto result = add(*plugin->api, *plugin->api->bindings); !result) return result;
        if (auto result = add(incoming, *incoming.bindings); !result) return result;
    }
    if (incoming.engine) {
        names.clear();
        const Module core{.name = "AlphaEngine", .engine = coreApi()};
        if (core.engine)
            if (auto result = add(core, core.engine->exports); !result) return result;
        for (const auto& [key, plugin] : modules.entries())
            if (key != incoming.name && plugin->api->engine)
                if (auto result = add(*plugin->api, plugin->api->engine->exports); !result) return result;
        return add(incoming, incoming.engine->exports);
    }
    return {};
}

void BindingRegistry::refresh() {
    nativeModules.clear();
    services.clear();
    if (auto* api = coreApi()) services.push_back({api, {host, host.context}, NativeConcurrency::Concurrent});
    for (const auto& [_, plugin] : modules.entries()) {
        if (plugin->api->bindings) nativeModules.push_back(*plugin->api->bindings);
        if (plugin->api->engine)
            services.push_back({plugin->api->engine, {host, plugin->state}, plugin->api->engineConcurrency});
    }
    ++bindingRevision;
    syncLuaHints();
}

void BindingRegistry::syncLuaHints() const {
    if (luaHints.empty()) return;
    constexpr std::string_view header = "---@meta\n-- AlphaEngine generated module API\nEngine = {}\n";
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(luaHints, ec))) return;
    auto previous = readDocumentFile(luaHints);
    if (!previous || !previous->starts_with(header)) return;
    std::string content(header);
    content += "engine = Engine\n";
    for (const auto& service : services)
        if (service.api->luaHints) content += service.api->luaHints;
#if ALPHA_DOCUMENT_FORMATS
    constexpr std::string_view declaration = "---@class Alpha.Engine.Settings\n";
    if (const auto pos = content.find(declaration); pos != std::string::npos) {
        std::string fields;
        auto append = [&](std::string_view record) {
            if (record.starts_with(settingsHintTag)) fields += record.substr(settingsHintTag.size());
        };
        append(coreSettingsHints());
        for (const auto& [_, plugin] : modules.entries())
            for (const auto& section : plugin->api->sections())
                if (section.luaHints) append(section.luaHints);
        content.insert(pos + declaration.size(), fields);
    }
#endif
    if (*previous == content) return;
    std::ofstream stream(luaHints, std::ios::binary | std::ios::trunc);
    stream.write(content.data(), static_cast<std::streamsize>(content.size()));
    stream.close();
    if (!stream) host.log(host.context, "Cannot update Lua module hints");
}

#if !ALPHA_HAS_STATIC_REFLECTION && !defined(ALPHA_COMPAT_API)
const NativeApi* coreApi() noexcept { return nullptr; }
#endif

}
