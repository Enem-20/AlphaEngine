#include "core/World.hpp"
#include <map>
#include <span>

namespace Alpha::Engine::detail {
namespace {
bool valid(const NativeFunction& fn) {
    return fn.name && *fn.name && fn.score && fn.invoke && fn.op <= NativeOp::CheckedFunction &&
           fn.concurrency <= NativeConcurrency::Concurrent;
}

class ExportValidation {
    enum class Symbol { Namespace, Value, Function };
    struct Entry { Symbol kind; const Module* owner; };
    std::map<std::string_view, Entry> names;
    Status publish(const Module& api, const char* name, Symbol kind) {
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
    }

  public:
    Status add(const Module& api, const NativeExports& b) {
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
    }
};

Status validateScripts(const Module& incoming) {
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
    return {};
}
}

Status BindingRegistry::check(const Module& incoming) const {
    if (auto status = validateScripts(incoming); !status) return status;
    auto checkExports = [&](auto exports, const Module* core = nullptr) -> Status {
        ExportValidation table;
        if (core)
            if (auto result = table.add(*core, *exports(*core)); !result) return result;
        for (const auto& [key, plugin] : modules.entries()) {
            if (key == incoming.name) continue;
            if (auto* api = exports(*plugin->api))
                if (auto result = table.add(*plugin->api, *api); !result) return result;
        }
        return table.add(incoming, *exports(incoming));
    };
    if (incoming.bindings) {
        auto result = checkExports([](const Module& m) { return m.bindings; });
        if (!result) return result;
    }
    if (incoming.engine) {
        const Module core{.name = "AlphaEngine", .engine = coreApi()};
        return checkExports([](const Module& m) { return m.engine ? &m.engine->exports : nullptr; },
                            core.engine ? &core : nullptr);
    }
    return {};
}
}
