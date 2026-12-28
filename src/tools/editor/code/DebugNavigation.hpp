#pragma once

#include "DebugMarkers.hpp"
#include "DebugWorkspace.hpp"
#include <span>

namespace Editor {
struct DebugLocation {
    unsigned revision{};
    int frame{};
    bool lua{};
    bool operator==(const DebugLocation&) const = default;
};

class DebugNavigation {
    DebugLocation location_{};

  public:
    void reset(DebugMarkers& markers) {
        location_ = {};
        markers.clearLocation();
    }
    void follow(const auto& debugger, bool lua, const DebugWorkspace& workspace,
                DebugMarkers& markers, auto& open) {
        const DebugLocation next{debugger.stopRevision(), debugger.selectedFrame(), lua};
        if (next == location_ || debugger.frames().empty()) return;
        for (const auto& frame : debugger.frames()) {
            if (frame.level != next.frame) continue;
            location_ = next;
            reveal(frame, workspace, markers, open);
            return;
        }
    }
    static void reveal(const DebugFrame& frame, const DebugWorkspace& workspace,
                       DebugMarkers& markers, auto& open) {
        markers.clearLocation();
        if (frame.line < 1) return;
        auto file = workspace.source(frame.file);
        if (file.empty()) return;
        markers.current = file;
        markers.line = frame.line;
        open(file, frame.line);
    }
};

class DebugLocalSelection {
    DebugLocation location_{};
    int slot_{-1};

  public:
    void select(DebugLocation location, int slot) {
        location_ = location;
        slot_ = slot;
    }
    void clear() { slot_ = -1; }
    const DebugVariable* resolve(DebugLocation location, std::span<const DebugVariable> variables) {
        if (location_ != location || slot_ < 0 || std::size_t(slot_) >= variables.size()) {
            clear();
            return nullptr;
        }
        return &variables[slot_];
    }
};
}
