#pragma once
#include "RevisionJob.hpp"
#include <unordered_set>

namespace Editor::Vcs {
// Resolve an explicit selection against one status snapshot. Never fall back
// to another file when a selected change disappears during a refresh.
struct FileReview {
    using Kind = Request::Kind;
    using Paths = std::unordered_set<std::string>;
    using A = FileAction;
    // The user can edit a document in another tab after opening the review.
    // A checkout itself remains available to recover a read-only draft.
    static Status check(const Request& request, const std::filesystem::path& root, const auto& files) {
        if (auto s = request.checkDrafts(root); !s) return s;
        // A review of an existing shelf never reads from the working tree.
        if (request.reviewsShelf()) return {};
        if (request.kind == Kind::Sync) {
            for (const auto& item : request.sync->files)
                if (auto s = files.checkReplacement(root / revisionPath(item.path)); !s) return s;
            return {};
        }
        if (request.kind == Kind::Files && request.operation != A::Revert && request.operation != A::Unopen)
            return {};
        if (request.kind == Kind::Publish) {
            for (const auto& path : request.list.paths)
                if (auto s = files.check(root / revisionPath(path)); !s) return s;
            return {};
        }
        auto check = [&](const std::string& name) {
            const auto path = root / revisionPath(name);
            return request.kind == Kind::Files && request.operation == A::Revert
                ? files.checkReplacement(path) : files.check(path);
        };
        for (const auto& file : request.selected) {
            if (auto s = check(file.path); !s) return s;
            if (!file.from.empty())
                if (auto s = check(file.from); !s) return s;
        }
        return {};
    }
    static Result<Request> prepare(const Snapshot& repo, const Paths& paths, A action,
                                   const Changelist* target = nullptr) {
        using Alpha::Engine::fail;
        if (repo.provider != Provider::Perforce) return fail("Select a Perforce workspace first");
        Request request{.kind = Kind::Files, .provider = repo.provider, .operation = action};
        if (action == A::IgnoredAdds) request.kind = Kind::FindIgnored;
        else if (action == A::Reconcile) {
            request.kind = Kind::Apply;
            request.action = Action::Reconcile;
        } else if (target || action == A::DefaultList) {
            request.kind = Kind::Move;
            if (target) request.list = *target;
            else request.list.id = "default";
        }
        auto missing = paths;
        for (const auto& c : repo.changes) {
            if (action == A::IgnoredAdds) {
                if (c.staged && c.status == "add") request.selected.push_back(c);
                continue;
            }
            if (!missing.erase(c.path)) continue;
            if (request.kind == Kind::Move && request.list.id == c.changelist) continue;
            if (request.kind == Kind::Apply && !c.needsReconcile()) continue;
            if (!c.simpleAction() || !c.from.empty()) return fail("Review this paired or complex change separately: " + c.path);
            if ((action == A::Unopen || action == A::Revert) && !c.staged) continue;
            if (action == A::Checkout && c.staged) continue;
            if (action == A::Unlock && !c.locked) continue;
            if (action == A::Lock && c.locked) continue;
            request.selected.push_back(c);
        }
        if (action == A::Checkout || action == A::Lock || action == A::Exclusive) {
            for (const auto& file : missing) request.selected.push_back({file});
        } else if (!missing.empty() && action != A::IgnoredAdds)
            return fail("File is not in Changes: " + *missing.begin());
        if (request.selected.empty()) {
            if (action == A::IgnoredAdds) return fail("No files opened for add");
            if (action == A::Revert || action == A::Unopen) return fail("No open files. Reconcile previews are not checkouts.");
            if (action == A::Unlock) return fail("No submit locks held by this workspace");
            if (action == A::Checkout) return fail("Files already checked out");
            if (request.kind == Kind::Move) return fail("Select files outside the target changelist");
            return fail("No matching files for this action");
        }
        return request;
    }
    static std::string title(const Request& q) {
        if (q.kind == Kind::Move) return "Add / move selected files to CL " + q.list.id;
        switch (q.operation) {
        case A::Checkout: return "Check out for editing";
        case A::Lock: return "Check out and lock submit";
        case A::Unlock: return "Release submit lock";
        case A::Exclusive: return "Exclusive checkout (+l)";
        case A::Unopen: return q.selected.front().ignored ? "Clean ignored adds" : "Revert, keep local files";
        case A::Revert: return "Revert to synced revision";
        default: return {};
        }
    }
    static std::string_view detail(const Request& q) {
        if (q.kind == Kind::Move) return "Only listed working files will move. Shelved copies stay in the original changelist.";
        switch (q.operation) {
        case A::Lock: return "Other workspaces can still edit ordinary files, but cannot submit them.";
        case A::Unlock: return "Keep your checkout and file type. Release only your submit lock.";
        case A::Exclusive: return "Locks submit now. For ordinary files, +l blocks other edits after submission.";
        case A::Unopen: return "Cancel these opens. All local contents and local deletions are preserved.";
        case A::Revert: return "Back up edits, restore edits and deletions. Added files stay on disk.";
        default: return "Only the listed paths will be processed.";
        }
    }
};
} // namespace Editor::Vcs
