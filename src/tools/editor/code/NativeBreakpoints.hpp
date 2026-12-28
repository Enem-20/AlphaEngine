#pragma once

#include "DebugTypes.hpp"
#include "DebuggerMI.hpp"
#include <map>
#include <span>

namespace Editor {
class NativeBreakpoints {
    struct Entry {
        int number{};
        bool wanted{}, pending{};
    };
    std::map<DebugBreakpoint, Entry> entries_;

    static void reconcile(const DebugBreakpoint& point, Entry& entry, auto& enqueue) {
        if (entry.pending || entry.wanted == bool(entry.number)) return;
        entry.pending = true;
        enqueue(point, entry.number);
    }

  public:
    void clear() { entries_.clear(); }
    void update(std::span<const DebugBreakpoint> points, auto enqueue) {
        for (auto& [_, entry] : entries_) entry.wanted = false;
        for (const auto& point : points) entries_[point].wanted = true;
        for (auto& [point, entry] : entries_) reconcile(point, entry, enqueue);
    }
    bool complete(const DebugBreakpoint& point, std::string_view response, auto enqueue) {
        auto it = entries_.find(point);
        if (it == entries_.end() || !it->second.pending) return false;
        auto& entry = it->second;
        entry.pending = false;
        if (response.starts_with("^error")) {
            if (!entry.number) entries_.erase(it);
            return true;
        }
        if (entry.number) entry.number = 0;
        else {
            entry.number = DebuggerMI::number(DebuggerMI::find(response, "bkpt"), "number");
            if (entry.number <= 0) {
                entries_.erase(it);
                return false;
            }
        }
        if (!entry.wanted && !entry.number) entries_.erase(it);
        else reconcile(point, entry, enqueue);
        return true;
    }
};
}
