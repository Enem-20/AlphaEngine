#pragma once

#if !ALPHA_PS1
#include "DebugStack.hpp"
#include "DebugTransport.hpp"
#include <mutex>

extern "C" {
#include <luajit.h>
}

namespace Alpha::LuaDebug {
class DebugHook {
    std::mutex gate_;
    DebugTransport transport_;
    lua_State* stepping_{};
    int level_{};

    void line(lua_State* vm, lua_Debug* record) {
        std::lock_guard lock(gate_);
        transport_.refresh();
        if (!transport_.hasBreakpoints() && !transport_.pauseRequested() && stepping_ != vm) return;
        if (record->currentline <= 0 || !lua_getinfo(vm, "S", record) || !record->source) return;
        const auto source = DebugStack::source(record->source);
        if (!transport_.matches(source, record->currentline)) {
            if (!transport_.pauseRequested() && stepping_ != vm) return;
            if (!transport_.contains(source)) return;
            if (!transport_.pauseRequested() && DebugStack::depth(vm) > level_) return;
        }
        const auto frames = DebugStack::read(vm, [&](Id id) { return transport_.contains(id); });
        if (frames.empty()) return;
        const auto action = transport_.wait(frames);
        if (action == "in" || action == "over" || action == "out") {
            stepping_ = vm;
            level_ = action == "in" ? 512 : DebugStack::depth(vm) - int(action == "out");
        } else if (!action.empty()) stepping_ = nullptr;
    }
    static DebugHook& instance() {
        static DebugHook hook;
        return hook;
    }

  public:
    static bool active() { return instance().transport_.active(); }
    static void trace(lua_State* vm, lua_Debug* record) {
        if (record->event == LUA_HOOKLINE) instance().line(vm, record);
    }
    static void attach(lua_State* vm) {
        if (!active()) return;
        luaJIT_setmode(vm, 0, LUAJIT_MODE_ENGINE | LUAJIT_MODE_OFF);
        lua_sethook(vm, trace, LUA_MASKLINE, 0);
    }
};
}
#endif
