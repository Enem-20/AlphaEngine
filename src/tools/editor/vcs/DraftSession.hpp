#pragma once
#include "LocalDrafts.hpp"
#include "Repository.hpp"
#include <map>

namespace Editor::Vcs {
// Only document editors see this overlay. A local draft never grants write
// permission to a tree operation, a build, or a Perforce command.
class DraftSession {
    using Path = std::filesystem::path;
    LocalDrafts files_;
    std::map<Path, std::string> conflicts_;
    std::string notice_;
    std::uint64_t revision_{};

  public:
    struct Update {
        Path path;
        std::string_view before, after;
    };
    void bind(const Path& root, const Path& folder, std::string_view connection) {
        conflicts_.clear();
        notice_.clear();
        ++revision_;
        if (folder.empty() || connection.empty()) files_ = {};
        else files_.bind(root, folder, connection);
    }
    bool saved(const Path& path) const { return files_.contains(path); }
    auto size() const { return files_.size(); }
    auto revision() const { return revision_; }
    auto paths() const { return files_.paths(); }
    auto location(const Path& path) const { return files_.location(path); }
    auto baseline(const Path& path) const { return files_.baseline(path); }
    auto read(const Path& path) const { return files_.read(path); }
    std::string takeNotice() { return std::exchange(notice_, {}); }
    bool empty() const { return files_.empty(); }
    SaveCheckout describe(const Path& path, SaveCheckout access) const {
        if (!saved(path)) return access;
        if (auto it = conflicts_.find(path); it != conflicts_.end()) {
            access.message = it->second;
            access.reason = AccessReason::Pending;
        } else if (access.state == SaveState::Checking) {
            access.message = "Local draft. Checking checkout status.";
        } else if (access.message.empty()) {
            access.message = "Saved locally. Waiting for automatic checkout.";
        }
        access.state = SaveState::Draft;
        return access;
    }
    // A confirmed untracked file has no checkout. Apply the same baseline
    // checks before returning a private save to that local file.
    Status apply(const Path& path, SaveState confirmed) {
        if (!saved(path)) return {};
        if (auto s = files_.apply(path); !s) {
            const auto message = "Draft kept separately. " + s.error();
            if (conflicts_[path] != message) notice_ = conflicts_[path] = message;
            return Alpha::Engine::fail(message);
        }
        ++revision_;
        notice_ = confirmed == SaveState::Untracked
            ? "Draft applied to the untracked file. Use Reconcile to add it."
            : "Local draft applied to the checked-out file. Review it before Shelve or Submit.";
        conflicts_.erase(path);
        return {};
    }
    // Hold the binding lock for the transaction. A concurrent fstat must not
    // promote a partially saved batch, even when the last write fails.
    Status save(std::span<const Update> writes) {
        if (writes.empty()) return {};
        std::vector<bool> previous;
        previous.reserve(writes.size());
        for (const auto& item : writes) {
            const bool existed = saved(item.path);
            if (auto status = files_.write(item.path, item.before, item.after); !status) {
                for (size_t i = previous.size(); i--;) {
                    const auto& undo = writes[i];
                    auto result = previous[i] ? files_.write(undo.path, undo.after, undo.before)
                                              : files_.discard(undo.path);
                    if (!result) status.error() += " / Draft rollback failed: " + result.error();
                }
                return status;
            }
            previous.push_back(existed);
        }
        ++revision_;
        notice_ = "Saved locally. Automatic checkout pending. Shelve and Submit require checkout.";
        return {};
    }
};
} // namespace Editor::Vcs
