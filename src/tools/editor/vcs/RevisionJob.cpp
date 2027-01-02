#include "RevisionJob.hpp"
#include "LocalArchive.hpp"
#include "LocalChanges.hpp"
#include "OfflineEdits.hpp"
#include "ProjectHistoryCache.hpp"
#include "WorkspaceBinding.hpp"
#include "RevertBackup.hpp"
#include "../core/FileStamp.hpp"

namespace Editor::Vcs {
// Check once at review and again in the worker. Another tab can save
// a draft while the confirmation dialog is open.
Status Request::checkDrafts(const std::filesystem::path& root) const {
    if (kind == Kind::Sync) {
        if (provider != Provider::Perforce || !sync || sync->files.empty() || sync->blocked())
            return Alpha::Engine::fail("Review the incoming files and resolve conflicts before syncing.");
        for (const auto& file : sync->files)
            if (OfflineEdits::drafted(root / revisionPath(file.path)))
                return Alpha::Engine::fail("Review the local draft before syncing " + file.path);
        return {};
    }
    if (provider != Provider::Perforce || !writes(kind) || operation == FileAction::Unlock || reviewsShelf()) return {};
    auto check = [&](const std::string& name) -> Status {
        if (!name.empty() && OfflineEdits::drafted(root / revisionPath(name)))
            return Alpha::Engine::fail("Local draft pending. Check out and review " + name + " first.");
        return {};
    };
    if (kind == Kind::Publish) {
        for (const auto& name : list.paths)
            if (auto s = check(name); !s) return s;
    } else {
        for (const auto& file : selected) {
            if (!grantsEdit(file))
                if (auto s = check(file.path); !s) return s;
            if (auto s = check(file.from); !s) return s;
        }
    }
    return {};
}
namespace {
using namespace Alpha::Engine;
struct Session {
    const Request& query;
    std::stop_token stop;
    Repository repo;
    LocalArchive archive;
    Response& output;
    std::filesystem::path root;

    void remember(Status s) {
        if (!s) output.warning = "Offline cache unavailable: " + s.error();
    }
    Status refresh() {
        if (query.kind == Request::Kind::Probe) {
            if (auto s = WorkspaceBinding::verify(root, repo); !s) return s;
        }
        if (!query.offline || query.kind != Request::Kind::Refresh) {
            auto snapshot = repo.status();
            if (snapshot) {
                if (snapshot->provider == Provider::Perforce)
                    remember(LocalChanges(root, archive, stop).connected(*snapshot));
                output.state = std::move(*snapshot);
                return {};
            }
            if (repo.provider() != Provider::Perforce || stop.stop_requested() || query.kind == Request::Kind::Probe)
                return fail(snapshot.error());
            output.warning = snapshot.error();
        }
        output.offline = true;
        auto last = LocalChanges(root, archive, stop).refresh();
        if (last)
            output.state = std::move(*last);
        else
            return fail(last.error());
        return {};
    }
    Status history() {
        if (!query.offline) {
            auto result = repo.history(query.path);
            if (result) {
                if (query.provider == Provider::Perforce) remember(archive.store(query.path, *result));
                output.history = std::move(*result);
                return {};
            }
            if (query.provider != Provider::Perforce || stop.stop_requested()) return fail(result.error());
            output.warning = result.error();
        }
        output.offline = true;
        output.history = archive.history(query.path);
        return {};
    }
    Result<std::string> revision(const std::string& rev) {
        if (stop.stop_requested()) return fail("Cancelled");
        // Absence in the local baseline is distinct from an unavailable depot revision.
        if (query.provider == Provider::Perforce && query.offline && rev == "local-add") return std::string{};
        const auto& path = rev == "head" && !query.from.empty() ? query.from : query.path;
        if (rev == "draft" && query.provider == Provider::Perforce) {
            const auto file = root / revisionPath(path);
            if (!OfflineEdits::drafted(file)) return fail("Draft already applied. Refresh the comparison.");
            return OfflineEdits::read(file);
        }
        if (rev == "work") {
            // Reading a known deletion in offline mode must not query the depot.
            if (query.deleted || query.offline) {
                std::error_code ec;
                if (!std::filesystem::exists(root / revisionPath(path), ec) && !ec) {
                    if (query.deleted) return std::string{};
                    return fail("Working file missing. Refresh to review deletion");
                }
            }
            return repo.read(path, rev);
        }
        if (query.provider != Provider::Perforce) return repo.read(path, rev);
        if (!output.offline) {
            auto bytes = repo.read(path, rev);
            if (bytes) {
                remember(archive.store(path, rev, *bytes));
                return bytes;
            }
            if (stop.stop_requested()) return fail("Cancelled");
            output.offline = true;
            output.warning = bytes.error();
        }
        auto cached = archive.load(path, rev);
        // This is a local pre-edit copy, never a substitute for a requested
        // depot revision. Use it only for the default working-copy comparison.
        if (!cached && rev == "have" && (query.a == "work" || query.b == "work")) {
            auto original = OfflineEdits::original(root, revisionPath(path));
            if (original) {
                output.localOriginal = true;
                return original;
            }
        }
        return cached;
    }
    Status show(std::string a, std::string b) {
        if (stop.stop_requested()) return fail("Cancelled");
        output.comparison = std::make_unique<DiffView>();
        output.comparison->load(revisionPath(query.path), std::move(a), std::move(b));
        return {};
    }
    Status compare() {
        output.offline = query.offline;
        auto a = revision(query.a);
        if (!a) return fail(a.error());
        auto b = revision(query.b);
        if (!b) return fail(b.error());
        return show(std::move(*a), std::move(*b));
    }
    auto projectRead(auto fetch, auto cached, auto store) {
        if (query.provider != Provider::Perforce) return fetch();
        ProjectHistoryCache cache(archive);
        if (!query.offline) {
            auto data = fetch();
            if (stop.stop_requested()) return decltype(data)(fail("Cancelled"));
            if (data) {
                remember(store(cache, *data));
                return data;
            }
            output.warning = data.error();
        }
        output.offline = true;
        return cached(cache);
    }
    Status projectHistory() {
        auto result = projectRead([&] { return repo.projectHistory(query.a, query.offset); },
                                  [&](auto& cache) { return cache.history(query.a); },
                                  [&](auto& cache, const auto& page) { return cache.store(query.a, page); });
        if (!result) return fail(result.error());
        output.history = std::move(result->history);
        output.hasMore = result->hasMore;
        return {};
    }
    Status projectChanges() {
        auto result =
            projectRead([&] { return repo.changes(query.a, query.b); },
                        [&](auto& cache) { return cache.changes(query.a, query.b); },
                        [&](auto& cache, const auto& changes) { return cache.store(query.a, query.b, changes); });
        if (!result) return fail(result.error());
        output.changes = std::move(*result);
        return {};
    }
    Status projectCompare() {
        if (query.selected.size() != 1 || query.selected.front().path != query.path)
            return fail("Select one changed file");
        const auto& change = query.selected.front();
        auto data =
            projectRead([&] { return repo.compare(change, query.a, query.b); },
                        [&](auto& cache) { return cache.compare(change, query.a, query.b); },
                        [&](auto& cache, const auto& pair) { return cache.store(change, query.a, query.b, pair); });
        if (!data) return fail(data.error());
        return show(std::move(data->first), std::move(data->second));
    }
    Status afterWrite() {
        if (auto s = refresh(); !s) {
            output.offline = query.provider == Provider::Perforce;
            output.warning = "Operation confirmed. Refresh status before continuing. " + s.error();
            output.refreshNeeded = true;
        }
        return {};
    }
    Status prepareList(std::atomic<size_t>& completed) {
        if (query.selected.empty() || query.description.empty()) return fail("Select files and describe the change");
        if (query.offline)
            if (auto s = WorkspaceBinding::verify(root, repo); !s) return s;
        auto latest = repo.status();
        if (!latest) return fail(latest.error());
        std::vector<const Change*> candidates;
        std::vector<std::string> paths;
        for (const auto& old : query.selected) {
            auto it = std::ranges::find(latest->changes, old.path, &Change::path);
            if (it == latest->changes.end() || it->status != old.status ||
                (!old.stamp.empty() && it->stamp != old.stamp) ||
                it->numbered())
                return fail("Change no longer matches the selection. Refresh " + old.path);
            if (!it->staged) {
                if (!it->needsReconcile()) return fail("Review this action separately in Changes: " + old.path);
                candidates.push_back(&*it);
            }
            paths.push_back(it->path);
        }
        for (auto* item : candidates) {
            if (auto s = repo.apply(Action::Reconcile, item->path, item->status, item->stamp); !s)
                return fail(item->path + "  " + s.error());
            completed = ++output.completed;
        }
        auto result = repo.create(query.description, paths);
        if (!result) return fail(result.error());
        output.list = std::move(*result);
        return afterWrite();
    }
    Status worktree() {
        if (query.provider != Provider::Perforce || query.offline) return fail("Refresh Perforce first");
        if (query.kind == Request::Kind::FindIgnored) {
            if (auto s = repo.verifyWorkspace(); !s) return s;
            auto ignored = repo.ignoredAdds(query.selected);
            if (!ignored) return fail(ignored.error());
            output.changes = std::move(*ignored);
            return {};
        }
        if (query.kind == Request::Kind::Move) {
            auto updated = repo.moveTo(query.list, query.selected);
            if (!updated) return fail(updated.error());
            if (query.list.id != "default") output.list = std::move(*updated);
            return {};
        }
        switch (query.operation) {
        case FileAction::Checkout: return repo.checkout(query.selected, Checkout::Edit);
        case FileAction::Lock: return repo.checkout(query.selected, Checkout::LockSubmit);
        case FileAction::Unlock: return repo.checkout(query.selected, Checkout::UnlockSubmit);
        case FileAction::Exclusive: return repo.checkout(query.selected, Checkout::ExclusiveType);
        case FileAction::Unopen: return repo.unopen(query.selected);
        case FileAction::Revert: {
            if (auto s = repo.verifyWorkspace(); !s) return s;
            auto backup = RevertBackup::save(root, archive.folder(), query.selected, stop);
            if (!backup) return fail(backup.error());
            output.backup = std::move(*backup);
            // A batch can be partially applied if the connection is lost.
            for (const auto& item : query.selected)
                if (item.status != "add") output.reload.emplace_back(root / revisionPath(item.path));
            return repo.revert(query.selected);
        }
        default: return fail("Invalid Perforce operation");
        }
    }
    Status previewSync() {
        auto result = repo.previewSync();
        if (!result) return fail(result.error());
        if (auto s = WorkspaceBinding::activateVerified(root); !s) return s;
        output.incoming = std::move(*result);
        return {};
    }
    Status syncWorkspace() {
        if (auto s = query.checkDrafts(root); !s) return s;
        if (!OfflineEdits::sameWorkspace(root)) return fail("Workspace changed. Review Get Latest again.");
        const auto& plan = *query.sync;
        const auto session = OfflineEdits::sessionToken();
        OfflineEdits::CheckoutBatch claims(session);
        // A failed transfer may have already written a subset of the files.
        // Only notify open documents of replacements that actually happened.
        auto stamp = [](const std::filesystem::path& path) {
            std::error_code ec;
            return std::pair{fileStamp(path, ec), std::filesystem::file_size(path, ec)};
        };
        std::vector<decltype(stamp(root))> before;
        before.reserve(plan.files.size());
        for (const auto& file : plan.files) {
            if (stop.stop_requested()) return fail("Cancelled");
            if (!claims.claim(file.path)) return fail("Checkout in progress or workspace changed. Review " + file.path);
            before.push_back(stamp(root / revisionPath(file.path)));
        }
        if (auto s = query.checkDrafts(root); !s) return s;
        if (session.stop_requested()) return fail("Workspace changed. Review Get Latest again.");
        auto result = repo.sync(plan);
        for (size_t i = 0; i < plan.files.size(); ++i) {
            const auto& file = plan.files[i];
            auto path = root / revisionPath(file.path);
            // A metadata-only operation never replaces a document, even if
            // Perforce lost the reply after closing the original checkout.
            if (!file.metadataOnly() && !result && stamp(path) == before[i]) continue;
            remember(archive.forgetAliases(file.path));
            if (!session.stop_requested()) OfflineEdits::invalidate(path);
            if (!file.metadataOnly()) output.reload.push_back(std::move(path));
        }
        if (!result) return result;
        output.synced = plan.change;
        return afterWrite();
    }
    Status execute(std::atomic<size_t>& completed) {
        if (query.provider != Provider::Perforce || !Request::writes(query.kind) || query.kind == Request::Kind::Sync)
            return run(completed);
        const bool closing = query.operation == FileAction::Revert || query.operation == FileAction::Unopen ||
                             (query.kind == Request::Kind::Publish && query.publish == Publish::Submit);
        const bool opening = query.opensForEdit();
        const auto session = OfflineEdits::sessionToken();
        if (auto s = query.checkDrafts(root); !s) return s;
        if (query.operation == FileAction::Unlock || (query.kind == Request::Kind::Publish && !closing))
            return run(completed);
        std::vector<std::string> paths;
        if (query.kind == Request::Kind::Publish)
            paths = query.list.paths;
        else {
            // Moving existing opens between changelists preserves their rights.
            for (const auto& item : query.selected)
                if (closing || (opening ? query.grantsEdit(item) : !item.staged)) paths.push_back(item.path);
        }
        OfflineEdits::CheckoutBatch claims(session);
        if (opening)
            for (const auto& path : paths)
                if (!claims.claim(path)) return fail("Checkout already in progress or workspace changed. Review " + path);
        // Do not discard confirmed checkouts on other files during an outage.
        if (closing && OfflineEdits::bound(root)) OfflineEdits::invalidate(paths);
        auto status = run(completed);
        if (OfflineEdits::bound(root)) {
            if (status && opening) {
                // A successful checkout and a local conflict are distinct. Never
                // replay the server write just because a draft could not apply.
                if (auto s = OfflineEdits::confirmOpened(paths, root, session); !s) output.warning = s.error();
            } else if (closing || status) OfflineEdits::invalidate(paths);
        }
        if (opening && status && !query.quick) return afterWrite();
        return status;
    }
    Status run(std::atomic<size_t>& completed) {
        switch (query.kind) {
        case Request::Kind::SyncPreview: return previewSync();
        case Request::Kind::Sync: return syncWorkspace();
        case Request::Kind::Probe:
        case Request::Kind::Refresh:
            return refresh();
        case Request::Kind::Compare:
            return compare();
        case Request::Kind::History:
            return history();
        case Request::Kind::ProjectHistory:
            return projectHistory();
        case Request::Kind::ProjectChanges:
            return projectChanges();
        case Request::Kind::ProjectCompare:
            return projectCompare();
        case Request::Kind::Create:
            return prepareList(completed);
        case Request::Kind::FindIgnored:
            return worktree();
        case Request::Kind::Move:
        case Request::Kind::Files:
            if (auto s = worktree(); !s) return s;
            if (query.quick || query.opensForEdit()) return {};
            return afterWrite();
        case Request::Kind::Publish:
        case Request::Kind::Inspect: {
            bool sending = query.kind == Request::Kind::Publish;
            auto result = sending ? repo.publish(query.publish, query.list) : repo.inspect(query.list.id);
            if (!result) return fail(result.error());
            output.list = std::move(*result);
            if (sending) return afterWrite();
            return {};
        }
        case Request::Kind::Apply:
            if (query.offline) return fail("Refresh status before opening files");
            for (auto& entry : query.selected) {
                if (stop.stop_requested()) return fail("Cancelled. Refresh to verify completed operations.");
                if (query.action == Action::Reconcile && !entry.needsReconcile()) continue;
                auto s = repo.apply(query.action, entry.path, entry.status, entry.stamp);
                if (!s) return fail(entry.path + "  " + s.error());
                completed = ++output.completed;
            }
            // The only follow-up is a read. Never replay a partial batch.
            if (query.opensForEdit()) return {};
            return afterWrite();
        }
        return fail("Unknown operation");
    }
};
} // namespace
void RevisionJob::submit(const std::filesystem::path& root, Request request) {
    if (running()) return;
    output_ = {};
    completed_ = 0;
    done_ = false;
    worker_ = std::jthread([this, root, query = std::move(request)](std::stop_token stop) {
        Session session{query, stop, Repository(root, query.provider, stop), LocalArchive(root), output_, root};
        auto result = session.execute(completed_);
        if (!result) output_.error = result.error();
        done_.store(true, std::memory_order_release);
    });
}
std::optional<Response> RevisionJob::take() {
    if (!running() || !done_.load(std::memory_order_acquire)) return {};
    worker_.join();
    return std::move(output_);
}
} // namespace Editor::Vcs
