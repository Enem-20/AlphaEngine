#pragma once
#include <Alpha/Contracts/Window.hpp>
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
    Definition,
    References,
    RenameSymbol,
    NavigateBack,
    NavigateForward,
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
    CycleBack,
    QuickFix,
    FormatDocument,
    InlayHints,
    BuildAllReleases
};

struct EditorKeys {
    using Cmd = EditorCommand;
    using Key = Alpha::Engine::Key;
    using Modifiers = Alpha::Engine::KeyModifier;
    struct Binding {
        Cmd command;
        Key key;
        std::string_view title, shortcut;
        bool selection;
    };
    static constexpr Binding editing[]{{Cmd::Cut, Key::X, "Cut", "Ctrl+X", true},
                                       {Cmd::Copy, Key::C, "Copy", "Ctrl+C", true},
                                       {Cmd::Paste, Key::V, "Paste", "Ctrl+V"},
                                       {Cmd::SelectAll, Key::A, "Select All", "Ctrl+A"},
                                       {Cmd::Complete, Key::Space, "Complete", "Ctrl+Space"},
                                       {Cmd::Find, Key::F, "Find", "Ctrl+F"},
                                       {Cmd::Replace, Key::H, "Replace", "Ctrl+H"},
                                       {Cmd::GoToLine, Key::G, "Go to Line", "Ctrl+G"},
                                       {Cmd::Undo, Key::Z, "Undo", "Ctrl+Z"},
                                       {Cmd::Redo, Key::Y, "Redo", "Ctrl+Y"}};
    static constexpr Cmd history(Key key, bool shift) {
        if (key == Key::Z) return shift ? Cmd::Redo : Cmd::Undo;
        return key == Key::Y ? Cmd::Redo : Cmd::None;
    }
    static Cmd pressedHistory(auto pressed, bool shift) {
        for (auto key : {Key::Y, Key::Z})
            if (pressed(key)) return history(key, shift);
        return Cmd::None;
    }
    static Cmd edit(Key key, Modifiers modifiers) {
        if (!Alpha::Engine::hasModifier(modifiers, Modifiers::Control)) return {};
        if (key == Key::S) return Cmd::Save;
        if (auto command = history(key, Alpha::Engine::hasModifier(modifiers, Modifiers::Shift)); command != Cmd::None)
            return command;
        for (auto& binding : editing)
            if (key == binding.key) return binding.command;
        return {};
    }
    static Cmd workspace(Key key, bool shift) {
        switch (key) {
        case Key::O:
            return Cmd::FindFile;
        case Key::F:
            return shift ? Cmd::FindText : Cmd::None;
        case Key::H:
            return shift ? Cmd::ReplaceText : Cmd::None;
        case Key::P:
            return Cmd::TogglePlay;
        case Key::B:
            return shift ? Cmd::BuildGame : Cmd::Build;
        case Key::S:
            return shift ? Cmd::SaveAll : Cmd::None;
        case Key::W:
            return Cmd::Close;
        case Key::Tab:
            return shift ? Cmd::CycleBack : Cmd::Cycle;
        default:
            return {};
        }
    }
};
}
