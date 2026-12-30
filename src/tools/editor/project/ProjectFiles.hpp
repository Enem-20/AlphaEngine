#pragma once
#include "FileAccess.hpp"
#include <Alpha/Contracts/Result.hpp>
#include <filesystem>
#include <functional>
#include <span>
#include <stop_token>
#include <string_view>

namespace Editor {
enum class ProjectChangeDirection { Replace, Undo };
enum class ProjectChangePhase { Verify, Write, Rollback };
struct ProjectChange;
using ProjectProgress = void (*)(void*, ProjectChangePhase, std::size_t, std::size_t);

// A document reads, checks and publishes through the same provider. A batch
// remains a single operation so providers can preserve rollback semantics.
struct ProjectFiles {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    using Reader = Alpha::Engine::Result<std::string> (*)(const Path&);
    Reader read;
    Status (*write)(const Path&, std::string_view before, std::string_view after);
    SaveCheckout (*access)(const Path&);
    bool (*active)();
    bool (*drafted)(const Path&);
    Status (*publish)(const Path&, std::span<const ProjectChange>, ProjectChangeDirection, std::stop_token,
                      ProjectProgress, void*);
    // Some SDK exporters own their own multi-file transaction including build
    // mirrors. Keep checkout permissions alive only while that transaction runs.
    using Prepare = std::function_ref<Status(const Path&, std::string_view)>;
    using Export = std::function_ref<Alpha::Engine::Result<std::string>(Prepare)>;
    Alpha::Engine::Result<std::string> (*exportAsset)(Export);
    std::size_t (*draftCount)();
    std::string (*takeNotice)();

    bool editable(const Path& path) const { return access(path).editable(); }
    void preview(const Path& path) const { (void)access(path); }
    bool draftMode(const Path& path) const { return access(path).localSave; }
    Status commit(const Path& root, std::span<const ProjectChange> changes,
                  ProjectChangeDirection direction = ProjectChangeDirection::Replace,
                  std::stop_token stop = {}, ProjectProgress progress = nullptr, void* context = nullptr) const {
        return publish(root, changes, direction, stop, progress, context);
    }
};
const ProjectFiles& workspaceFiles();
} // namespace Editor
