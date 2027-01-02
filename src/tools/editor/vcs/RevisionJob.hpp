#pragma once
#include "DiffView.hpp"
#include "Repository.hpp"
#include "FileActions.hpp"
#include <atomic>
#include <optional>
#include <thread>

namespace Editor::Vcs {
inline std::filesystem::path revisionPath(std::string_view text) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}
struct Request {
    enum class Kind {
        Refresh,
        Probe,
        SyncPreview,
        Sync,
        History,
        Compare,
        Apply,
        Files,
        FindIgnored,
        Move,
        Inspect,
        Create,
        Publish,
        ProjectHistory,
        ProjectChanges,
        ProjectCompare
    } kind{};
    Provider provider{};
    std::string path, from, a, b;
    bool offline{}, deleted{};
    Action action{};
    std::vector<Change> selected;
    std::string description;
    Changelist list;
    Publish publish{};
    std::size_t offset{};
    FileAction operation{};
    bool quick{};
    std::optional<SyncPlan> sync;
    bool reviewsShelf() const {
        return kind == Kind::Publish && provider == Provider::Perforce && publish == Publish::Review && list.shelved;
    }
    static bool writes(Kind kind) {
        return kind == Kind::Apply || kind == Kind::Create || kind == Kind::Publish ||
               kind == Kind::Move || kind == Kind::Files || kind == Kind::Sync;
    }
    bool opensForEdit() const {
        if (provider != Provider::Perforce) return false;
        if (kind == Kind::Apply) return action == Action::Edit;
        return kind == Kind::Files && (operation == FileAction::Checkout ||
                                      operation == FileAction::Exclusive || operation == FileAction::Lock);
    }
    // Locking a pending add or deletion does not grant an edit on an existing file.
    bool grantsEdit(const Change& file) const {
        return opensForEdit() && file.status != "delete" && (!file.staged || file.status == "edit");
    }
    Status checkDrafts(const std::filesystem::path& root) const;
};
struct Response {
    std::optional<Snapshot> state;
    std::optional<SyncPlan> incoming;
    std::string synced;
    std::optional<Changelist> list;
    std::vector<Revision> history;
    std::vector<Change> changes;
    std::vector<std::filesystem::path> reload;
    std::filesystem::path backup;
    bool hasMore{};
    std::unique_ptr<DiffView> comparison;
    std::string error, warning;
    bool offline{}, refreshNeeded{}, localOriginal{};
    size_t completed{};
};
class RevisionJob {
    Response output_;
    std::atomic<bool> done_{};
    std::atomic<size_t> completed_{};
    std::jthread worker_;

  public:
    bool running() const { return worker_.joinable(); }
    size_t completed() const { return completed_.load(); }
    void cancel() { worker_.request_stop(); }
    void submit(const std::filesystem::path& root, Request request);
    std::optional<Response> take();
};
} // namespace Editor::Vcs
