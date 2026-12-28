#pragma once
#include "LocalArchive.hpp"

namespace Editor::Vcs {

// A read-only view of worktree changes since the last successful server scan.
// An offline refresh never accepts a change or issues a command.
// Call both scan methods on workers. Concurrent scans of the same cache
// serialize and honor the supplied stop token while waiting.
class LocalChanges {
    std::filesystem::path root_;
    LocalArchive archive_;
    std::stop_token stop_;

  public:
    LocalChanges(const std::filesystem::path& root, const LocalArchive& archive, std::stop_token stop = {})
        : root_(root), archive_(archive), stop_(stop) {}
    [[nodiscard]] Status connected(const Snapshot& server) const;
    void initialize() const;
    [[nodiscard]] Result<Snapshot> refresh() const;
};
} // namespace Editor::Vcs
