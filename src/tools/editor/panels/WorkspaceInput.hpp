#pragma once
#include "Surface.hpp"

namespace Editor {
// Snapshot at a routing boundary. A command can open a different panel while
// processing this frame, so capture again before forwarding input to a new owner.
struct WorkspaceFocus {
    bool builds{}, history{}, finder{}, files{}, theme{}, extensions{};
    bool menu{}, context{}, dropdown{}, field{}, scrubbing{};

    constexpr bool choosing() const { return menu || context || dropdown || field; }
    constexpr bool captured() const {
        return builds || history || finder || files || theme || extensions || choosing() || scrubbing;
    }
    constexpr bool blocksEditor(bool reviewing) const {
        return reviewing || menu || context || dropdown || theme || extensions;
    }
    constexpr bool modal(bool confirmation, bool reviewing) const {
        return confirmation || history || finder || blocksEditor(reviewing);
    }
};

struct WorkspacePointer {
    PointerState mouse;
    MouseFrame gestures;

    static void block(Surface& ui) {
        ui.mouse = {};
        ui.gestures = {};
    }
    static WorkspacePointer take(Surface& ui) {
        return {std::exchange(ui.mouse, {}), std::exchange(ui.gestures, {})};
    }
    // A newly opened popup may be drawn immediately, but its opening click
    // belongs to the control underneath it.
    void restore(Surface& ui, bool alreadyOpen = true) const & {
        ui.mouse = mouse;
        ui.gestures = gestures;
        if (!alreadyOpen) ui.mouse.pressed = false;
    }
    void restore(Surface& ui) && {
        ui.mouse = mouse;
        ui.gestures = std::move(gestures);
    }
};
}
