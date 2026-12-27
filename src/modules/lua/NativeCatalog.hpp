#pragma once

#include "Bindings.hpp"

namespace Alpha::Engine::LuaBindings {
struct NativeCatalog {
    const NativeView& view;
    bool engine;

    std::size_t size() const { return engine ? view.serviceCount : view.moduleCount; }

    const NativeExports& operator[](std::size_t index) const {
        return engine ? view.services[index].api->exports : view.modules[index];
    }
};

void pushCall(lua_State* vm, Context& context, bool engine, NativeOp op, const char* type,
              const char* name, int first = 1);
}
