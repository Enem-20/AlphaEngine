#pragma once

#include "NativeCatalog.hpp"
#include "Overloads.hpp"
#include <span>

namespace Alpha::Engine::LuaBindings {
struct NativeDispatch {
    Overloads match;
    const NativeService* service{};

    static NativeDispatch resolve(NativeCatalog catalog, const NativeType* type, NativeOp op,
                                  const char* name, std::span<const NativeValue> args, bool invalid) {
        NativeDispatch call;
        call.match.invalid = invalid;
        auto consider = [&](const auto& api) {
            call.match.consider(api.functions, api.functionCount, op, name, args.data(), args.size());
        };
        if (type) {
            consider(*type);
        } else {
            for (std::size_t i = 0; i < catalog.size(); ++i) {
                consider(catalog[i]);
                if (!call.match.best) continue;
                if (catalog.engine) call.service = &catalog.view.services[i];
                break;
            }
        }
        return call;
    }

    NativeValue run(std::recursive_mutex& mutex, bool shared, void* object, const NativeValue* args) const {
        const bool concurrent = match.best->concurrency == NativeConcurrency::Concurrent ||
                                (service && service->concurrency == NativeConcurrency::Concurrent);
        std::unique_lock lock(mutex, std::defer_lock);
        if (shared && !concurrent) lock.lock();
        if (!service) return match.best->invoke(object, args);
        auto context = service->context;
        return match.best->invoke(&context, args);
    }
};
}
