#pragma once
#include <SDL3/SDL.h>
#include <array>
#include <string_view>

namespace Editor {
enum class EditorCommand {
    None,
    Cut,
    Copy,
    Paste,
    SelectAll,
    Complete,
    Find,
    Replace,
    GoToLine,
    Undo,
    Redo,
    Save,
    FindFile,
    FindText,
    ReplaceText,
    TogglePlay,
    Build,
    BuildGame,
    SaveAll,
    Close,
    Cycle,
    CycleBack
};

struct EditorKeys {
    using Cmd = EditorCommand;
    struct Binding {
        Cmd command;
        SDL_Scancode key;
        std::string_view title, shortcut;
        bool selection;
    };
    static constexpr Binding editing[]{{Cmd::Cut, SDL_SCANCODE_X, "Cut", "Ctrl+X", true},
                                       {Cmd::Copy, SDL_SCANCODE_C, "Copy", "Ctrl+C", true},
                                       {Cmd::Paste, SDL_SCANCODE_V, "Paste", "Ctrl+V"},
                                       {Cmd::SelectAll, SDL_SCANCODE_A, "Select All", "Ctrl+A"},
                                       {Cmd::Complete, SDL_SCANCODE_SPACE, "Complete", "Ctrl+Space"},
                                       {Cmd::Find, SDL_SCANCODE_F, "Find", "Ctrl+F"},
                                       {Cmd::Replace, SDL_SCANCODE_H, "Replace", "Ctrl+H"},
                                       {Cmd::GoToLine, SDL_SCANCODE_G, "Go to Line", "Ctrl+G"},
                                       {Cmd::Undo, SDL_SCANCODE_Z, "Undo", "Ctrl+Z"},
                                       {Cmd::Redo, SDL_SCANCODE_Y, "Redo", "Ctrl+Y"}};
    static Cmd edit(const SDL_KeyboardEvent& e) {
        if (!(e.mod & SDL_KMOD_CTRL)) return {};
        if (e.scancode == SDL_SCANCODE_S) return Cmd::Save;
        if (e.scancode == SDL_SCANCODE_Z && (e.mod & SDL_KMOD_SHIFT)) return Cmd::Redo;
        for (auto& binding : editing)
            if (e.scancode == binding.key) return binding.command;
        return {};
    }
    static Cmd workspace(SDL_Scancode code, bool shift) {
        switch (code) {
        case SDL_SCANCODE_O:
            return Cmd::FindFile;
        case SDL_SCANCODE_F:
            return shift ? Cmd::FindText : Cmd::None;
        case SDL_SCANCODE_H:
            return shift ? Cmd::ReplaceText : Cmd::None;
        case SDL_SCANCODE_P:
            return Cmd::TogglePlay;
        case SDL_SCANCODE_B:
            return shift ? Cmd::BuildGame : Cmd::Build;
        case SDL_SCANCODE_S:
            return shift ? Cmd::SaveAll : Cmd::None;
        case SDL_SCANCODE_W:
            return Cmd::Close;
        case SDL_SCANCODE_TAB:
            return shift ? Cmd::CycleBack : Cmd::Cycle;
        default:
            return {};
        }
    }
};
}
