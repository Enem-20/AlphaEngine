#pragma once

#include "TransformTool.hpp"

namespace Editor {
struct SceneShortcuts {
    using Key = Alpha::Engine::Key;

    static Key direction(auto pressed) {
        for (auto key : {Key::Up, Key::Down, Key::Left, Key::Right, Key::PageUp, Key::PageDown})
            if (pressed(key)) return key;
        return {};
    }

    static bool handle(auto pressed, TransformTool& tool, Navigation& navigation, auto spatial, bool& snap) {
        if (pressed(Key::W))
            tool.setMode(TransformTool::Mode::Move);
        else if (pressed(Key::E))
            tool.setMode(TransformTool::Mode::Rotate);
        else if (pressed(Key::R))
            tool.setMode(TransformTool::Mode::Scale);
        else if (pressed(Key::X) && spatial())
            tool.axis(1);
        else if (pressed(Key::Y) && spatial())
            tool.axis(2);
        else if (pressed(Key::Z) && spatial())
            tool.axis(3);
        else if (pressed(Key::T))
            tool.toggleGizmo();
        else if (navigation.mode != Navigation::Look && pressed(Key::S))
            snap = !snap;
        else if (navigation.mode != Navigation::Look && (pressed(Key::LeftBracket) || pressed(Key::RightBracket)))
            tool.adjustSnap(spatial(), pressed(Key::RightBracket) ? 1 : -1);
        else if (pressed(Key::F))
            navigation.focus = true;
        else if (pressed(Key::Home))
            navigation.reset = true;
        else
            return false;
        return true;
    }
};
}
