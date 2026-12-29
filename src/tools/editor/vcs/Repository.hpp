#pragma once
#include <Alpha/Contracts/Result.hpp>
#include <filesystem>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Editor::Vcs {
using Alpha::Engine::Result;
using Alpha::Engine::Status;

enum class Provider { Auto, Git, Perforce };
enum class Action { Stage, Unstage, Edit, Add, Reconcile };
enum class Checkout { Edit, LockSubmit, UnlockSubmit, ExclusiveType };
enum class Publish { Shelve, Submit };
enum class SaveState { Open, Untracked, Blocked, Offline, Checking, Unbound, Draft };
enum class AccessReason { None, Checkout, Locked, Outdated, Mapping, Pending };
struct SaveCheckout {
    std::string path;
    SaveState state{SaveState::Blocked};
    std::string message;
    bool exclusive{};
    AccessReason reason{AccessReason::None};
    bool added{}; // An open for add is not an edit of the synced file.
    bool localSave{}; // Private storage is available independently of workspace permissions.
    bool syncing{};   // A checkout is running. Local saves remain available.
};
struct Changelist {
    std::string id, owner, client, description, stamp;
    bool submitted{}, shelved{};
    std::vector<std::string> paths;
    std::string server;
    std::vector<std::string> actions;
    // A shelf can outlive all opens and even the original client view.
    // Depot paths must never be treated as local publication targets.
    struct ShelvedFile {
        std::string depot, action, revision, digest;
        bool operator==(const ShelvedFile&) const = default;
    };
    std::vector<ShelvedFile> shelf;
    bool operator==(const Changelist&) const = default;
};
struct Change {
    std::string path, status, from;
    bool staged{}, unstaged{};
    std::string changelist, stamp;
    bool ignored{}, locked{}, exclusive{};
    bool numbered() const { return !changelist.empty() && changelist != "default"; }
    bool simpleAction() const { return status == "add" || status == "edit" || status == "delete"; }
    // fstat -Ro reports an actual open, reconcile -n only proposes an action.
    bool needsReconcile() const { return !staged && !numbered() && simpleAction(); }
};
struct Revision {
    std::string id, author, date, message;
};
struct ProjectPage {
    static constexpr unsigned limit = 250;
    std::vector<Revision> history;
    bool hasMore{};
};
using RevisionPair = std::pair<std::string, std::string>;
struct Snapshot {
    Provider provider{};
    std::string branch;
    std::vector<Change> changes;
    std::vector<std::string> branches;
};
struct SyncFile {
    std::string path, action, revision, depot, conflict, have;
    bool operator==(const SyncFile&) const = default;
};
struct SyncPlan {
    std::string client, change, identity, stream;
    std::vector<SyncFile> files;
    bool blocked() const {
        for (const auto& file : files)
            if (!file.conflict.empty()) return true;
        return false;
    }
    bool operator==(const SyncPlan&) const = default;
};

class Repository {
    std::filesystem::path root_;
    Provider provider_;
    std::stop_token cancel_;
    Result<Provider> resolve();

  public:
    Repository(std::filesystem::path root, Provider provider = Provider::Auto, std::stop_token cancel = {})
        : root_(std::move(root)), provider_(provider), cancel_(cancel) {}
    Provider provider() const {return provider_;}
    // Read-only, cancellable Perforce probe for a background worker. Leaves
    // provider selection, local caches and offline editing permissions alone.
    Status verifyWorkspace() const;
    Result<Snapshot> status();
    // Get Latest is scoped to this project. Revalidate the reviewed workspace
    // and revisions before transferring. After interruption preview again.
    Result<SyncPlan> previewSync();
    Status sync(const SyncPlan& expected);
    Result<Changelist> inspect(const std::string& id);
    Result<Changelist> create(const std::string& description, std::span<const std::string> paths);
    // Use the reviewed numbered changelist or a target with id "default".
    // Only a numbered target returns a changelist suitable for publishing.
    Result<Changelist> moveTo(const Changelist& target, std::span<const Change> files);
    // Cancel only the specified opens, keeping the local files and edits.
    Status unopen(std::span<const Change> files);
    Status checkout(std::span<const Change> files, Checkout mode);
    // Read only. Only an owned open or confirmed untracked file allows writing to the workspace.
    Result<std::vector<SaveCheckout>> editAccess(std::span<const std::string> paths);
    Result<std::vector<Change>> ignoredAdds(std::span<const Change> files);
    // Restore reviewed edits and deletions. New files stay on disk.
    Status revert(std::span<const Change> files);
    Result<Changelist> publish(Publish action, const Changelist& expected);
    Result<std::vector<Revision>> history(const std::string& path);
    // Project history is scoped to the active branch or submitted changelists.
    // Continue from the first Git SHA or the last P4 @change of the previous page.
    Result<ProjectPage> projectHistory(const std::string& cursor = {}, std::size_t offset = 0);
    Result<std::vector<Change>> changes(const std::string& a, const std::string& b);
    Result<RevisionPair> compare(const Change& change, const std::string& a, const std::string& b);
    // Up to 64 MiB, exact bytes. Project-relative path. Use "work" for local.
    // Git accepts "index", "head", a branch or a commit. Perforce accepts
    // "have", "head", "#n", "n" and "@changelist". Metadata limit is 16 MiB.
    Result<std::string> read(const std::string& path, const std::string& revision);
    Status apply(Action action, const std::string& path, std::string_view expectedStatus = {},
                 std::string_view stamp = {});
};
} // namespace Editor::Vcs
