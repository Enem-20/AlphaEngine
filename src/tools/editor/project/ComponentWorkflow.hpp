#pragma once

#include "ComponentHistory.hpp"
#include "EditorProject.hpp"
#include "PlayApi.hpp"

namespace Editor {
class ComponentWorkflow {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    using Direction = ProjectChangeDirection;
    ComponentHistory history_;
    std::string recovery_;

  public:
    bool recovering() const { return !recovery_.empty(); }
    bool busy() const { return history_.busy() || recovering(); }
    bool available(bool redo) const { return redo ? history_.redoable() : history_.undoable(); }
    Status begin(const Path& file, const Path& target, bool redo, auto& script, auto& document, auto& build) {
        using Alpha::Engine::fail;
        auto& root = Editor::project.root;
        if (build.running() || busy()) return fail("Wait for the current build");
        if (document.dirty || script.pending()) return fail("Save scene and file edits before changing components");
        auto check = [&](const ComponentPatch& patch, Direction direction) {
            return script.validateProjectChanges(patch.files, direction);
        };
        if (auto status = history_.begin(root, file, target, redo, check); !status) return status;
        if (auto status = build.start(); !status) return reject(std::move(status));
        return {};
    }
    Status reject(Status error) {
        if (auto status = history_.rollback(Editor::project.root); !status)
            error.error() += " / Cannot roll back component files: " + status.error();
        else error.error() += " / Component files restored";
        return error;
    }
    Status recover(Status error, auto& build) {
        if (auto status = history_.rollback(Editor::project.root); !status)
            return Alpha::Engine::fail(error.error() + " / Cannot roll back component files: " + status.error());
        if (auto status = build.start(); !status)
            return Alpha::Engine::fail(error.error() + " / Files restored. Rebuild the game module");
        recovery_ = std::move(error).error();
        return {};
    }
    Status restored(Status status) {
        auto error = std::exchange(recovery_, {});
        return Alpha::Engine::fail(error + (status ? " / Component files and module restored" :
            " / Files restored. Module rebuild failed: " + status.error()));
    }
    Status validate(const PlayApi& api) const {
        const auto& patch = history_.pending();
        const bool undo = history_.direction() == Direction::Undo;
        const auto& removed = undo ? patch.to : patch.from;
        const auto& added = undo ? patch.from : patch.to;
        std::vector<ComponentSource> types;
        api.describe(types);
        auto count = [&](const std::string& name) {
            return std::ranges::count_if(types, [&](const auto& entry) { return entry.value.type == name; });
        };
        if ((!removed.empty() && count(removed)) || (!added.empty() && count(added) != 1))
            return Alpha::Engine::fail("Component registration did not match the file changes");
        return {};
    }
    Status accept(auto& script) {
        const auto& patch = history_.pending();
        const auto direction = history_.direction();
        const auto& oldName = direction == Direction::Replace ? patch.from : patch.to;
        const auto& newName = direction == Direction::Replace ? patch.to : patch.from;
        const auto folder = Editor::project.root / "src/components";
        Status result{};
        if (!oldName.empty()) {
            for (const char* ext : {".hpp", ".cpp"}) {
                if (patch.missingSource && std::string_view(ext) == ".cpp") continue;
                const auto path = folder / (oldName + ext);
                auto status = newName.empty() ? script.fileRemoved(path) : script.fileMoved(path, folder / (newName + ext));
                if (!status) result = std::move(status);
            }
        }
        script.acceptProjectChanges(std::span(patch.files).first(patch.references), direction);
        history_.accept();
        return result;
    }
};
}
