#pragma once
#include "BuildOperation.hpp"
#include "Creator.hpp"
#include "EditorCommand.hpp"
#include <optional>

namespace Editor {
// Translate named actions from the workspace menu, Lua toolbar and extensions.
// Play mode admits a smaller set of commands and is routed separately.
struct WorkspaceCommands {
    static constexpr EditorCommand edit(std::string_view key) {
        using Cmd = EditorCommand;
        if (key == "Save") return Cmd::SaveAll;
        if (key == "CloseFile") return Cmd::Close;
        if (key == "UndoScene" || key == "Undo") return Cmd::Undo;
        if (key == "RedoScene" || key == "Redo") return Cmd::Redo;
        if (key == "Build") return Cmd::Build;
        if (key == "BuildGame") return Cmd::BuildGame;
        if (key == "BuildAllReleases") return Cmd::BuildAllReleases;
        if (key == "FindFile") return Cmd::FindFile;
        if (key == "FindText") return Cmd::FindText;
        if (key == "ReplaceText") return Cmd::ReplaceText;
        return Cmd::None;
    }
    static constexpr std::optional<Creator::Kind> create(std::string_view key) {
        if (key == "NewComponent") return Creator::Component;
        if (key == "NewScript") return Creator::Script;
        if (key == "NewUI") return Creator::Screen;
        if (key == "NewShader") return Creator::Shader;
        if (key == "NewMaterial") return Creator::Material;
        if (key == "NewDialogue") return Creator::Graph;
        return {};
    }
    static constexpr std::optional<BuildOperation> maintenance(std::string_view key) {
        if (key == "Clean") return BuildOperation::Clean;
        if (key == "Rebuild") return BuildOperation::Rebuild;
        if (key == "ResetCMake") return BuildOperation::Reconfigure;
        return {};
    }
};
}
