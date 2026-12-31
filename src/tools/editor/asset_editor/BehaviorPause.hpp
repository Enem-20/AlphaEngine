#pragma once
#include "BehaviorModel.hpp"
#include <optional>

namespace Editor::Behavior {
using Trace = Alpha::Engine::BehaviorTrace;

// A pending edit belongs to a single node occurrence. Carrying the text to a
// different step could silently change another invocation in a Repeat loop.
struct NodeEdit {
    Trace::Output output;
    std::string text;
    std::optional<Trace::Decision> submit(Trace::Command command) const noexcept {
        Trace::Decision decision{command};
        if (text.empty() || command == Trace::Command::Detach) return decision;
        const auto end = text.data() + text.size();
        auto parsed = std::from_chars(text.data(), end, decision.value);
        if (parsed.ec != std::errc{} || parsed.ptr != end || !Trace::accepts(output, decision.value)) return {};
        decision.replace = true;
        return decision;
    }
};

Trace::Inspector attachPauseWindow(std::uint64_t key, const Graph& graph);
} // namespace Editor::Behavior
