#pragma once

#include "StageField.hpp"
#include "EditorCommand.hpp"
#include <algorithm>

namespace Editor {
struct StageInput {
    using Key = Alpha::Engine::Key;
    using Mod = Alpha::Engine::KeyModifier;
    using Cmd = EditorCommand;

    static void handle(StageField& field, const auto& events, Alpha::Engine::Window* window, auto dispatch) {
        if (field.active()) {
            const bool save = std::ranges::any_of(events, [](const auto& event) {
                return event.key.scancode == Key::S && (event.key.mod & Mod::Control);
            });
            if (!save)
                field.handle(events, window);
            else
                dispatch(Cmd::SaveAll);
            return;
        }
        for (const auto& event : events) {
            const auto& key = event.key;
            if (!(key.mod & Mod::Control) || key.repeat) continue;
            const auto command = key.scancode == Key::S ? Cmd::SaveAll
                                                        : EditorKeys::history(key.scancode, key.mod & Mod::Shift);
            if (command != Cmd::None) dispatch(command);
        }
    }
};
}
