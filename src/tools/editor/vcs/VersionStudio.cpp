#include "VersionStudio.hpp"
#include "RevisionJob.hpp"
#include "ProjectReview.hpp"
#include "RepositorySetup.hpp"
#include "LocalArchive.hpp"
#include "ConnectionWatch.hpp"
#include "WorkspaceBinding.hpp"
#include "FileReview.hpp"
#include "SyncReview.hpp"
#include "SwarmReview.hpp"
#include "SwarmCommentsPanel.hpp"
#include "RevisionMenu.hpp"
#include "DraftPanel.hpp"
#include "ProjectCTest.hpp"
#include <future>

namespace Editor::Vcs {
namespace {
using Kind = Request::Kind;
using Path = std::filesystem::path;
std::string textPath(const Path& path) {
    auto data = path.generic_u8string();
    return {reinterpret_cast<const char*>(data.data()), data.size()};
}
using namespace revision_ui;
} // namespace

struct VersionStudio::State {
    Path root;
    StudioFiles* files{};
    Snapshot repo;
    std::vector<Revision> log;
    std::vector<size_t> shown;
    std::unordered_set<std::string> selected;
    PerforceSelection checked;
    std::string path, from, left, right, message, filter, description, unverified, inspecting;
    std::string writeError, reviewError, swarmStatus;
    bool canRequestReview{}, reviewTag{};
    std::unique_ptr<DiffView> comparison;
    std::optional<Changelist> list;
    std::optional<Request> confirm;
    SyncReview incoming;
    SwarmCommentsPanel comments;
    std::future<Status> localTests;
    std::stop_source cancelTests;
    bool testsPassed{}, autoCheck{};
    void startTests() {
        testsPassed=false;
        reviewError.clear();
        cancelTests = {};
        localTests = std::async(std::launch::async, [cmake=pathFromUtf8(Editor::project.cmake),
                                build=Editor::project.build, token=cancelTests.get_token()] {
            std::string output;
            return runProjectCTest(cmake,build,token,output);
        });
    }
    ~State() { cancelTests.request_stop(); }
    RevisionMenu menu;
    DraftPanel drafts;
    DraftRefresh applied{OfflineEdits::appliedRevision()};
    std::optional<DraftCheckout> draftReview;
    FileReview::Paths targets;
    FileAction quick{};
    std::string recovery;
    std::optional<size_t> current;
    RevisionJob job;
    ConnectionWatch connection;
    RepositorySetup setup;
    std::optional<ProjectReview> project;
    Kind pending{};
    int top{}, bottom{}, review{};
    bool active{true}, offline{}, localOriginal{}, locked{}, branches{}, filtering{}, describing{}, failed{},
        closing{};
    float elapsed{};
    bool p4() const { return repo.provider == Provider::Perforce; }
    bool busy() const { return job.running(); }
    const Change* change() const { return current ? &repo.changes[*current] : nullptr; }
    bool localAdd() const { return p4() && offline && change() && change()->status == "add"; }
    void problem(std::string error) {
        message = std::move(error);
        failed = true;
    }
    void visible() {
        shown.clear();
        for (size_t i = 0; i < repo.changes.size(); ++i) {
            auto& c = repo.changes[i];
            if (filter.empty() || c.path.contains(filter) || c.changelist.contains(filter)) shown.push_back(i);
        }
        top = 0;
    }
    void submit(Request request) {
        if (busy()) return;
        pending = request.kind;
        if (pending == Kind::Refresh || Request::writes(pending) || pending == Kind::Inspect || pending == Kind::SyncPreview)
            writeError.clear();
        if (pending == Kind::SyncPreview || pending == Kind::Sync) {
            connection.cancel();
        } else if (project) {
            // Opening or refreshing always attempts a live read. Once the
            // server has failed, browse cached pairs while the probe retries.
            if (pending != Kind::ProjectHistory || request.offset) request.offline = offline;
        } else if (pending != Kind::Compare && pending != Kind::History)
            connection.cancel();
        elapsed = 0;
        failed = false;
        if (pending != Kind::Compare) message.clear();
        job.submit(root, std::move(request));
    }
    void refresh(Provider provider) {
        if (busy()) return;
        if (provider != Provider::Perforce) drafts.open = false;
        if (provider == Provider::Perforce) OfflineEdits::refreshAccess();
        project.reset();
        filtering = false;
        if (provider != repo.provider) {
            selected.clear();
            repo = Snapshot{provider};
            comparison.reset();
            list.reset();
            current.reset();
            shown.clear();
            log.clear();
            offline = false;
            left.clear();
        }
        // The file list is always available first. A slow depot cannot hold it up.
        submit({.kind = Kind::Refresh, .provider = provider, .offline = provider == Provider::Perforce});
    }
    void showHistory() {
        if (busy()) return;
        connection.cancel();
        filtering = false;
        comparison.reset();
        list.reset();
        submit(project.emplace().history(repo.provider));
    }
    void compare() {
        if (path.empty() || busy()) return;
        comparison.reset();
        localOriginal = false;
        auto c = change();
        submit({.kind = Kind::Compare,
                .provider = repo.provider,
                .path = path,
                .from = from,
                .a = left,
                .b = right,
                .offline = offline,
                .deleted = c && (p4() ? c->status.ends_with("delete") : c->status.contains("D"))});
    }
    void select(const std::string& file, bool keep = false) {
        if (busy()) return;
        bool same = path == file;
        path = file;
        current.reset();
        from.clear();
        auto it = std::ranges::find(repo.changes, path, &Change::path);
        if (it != repo.changes.end()) {
            current = size_t(it - repo.changes.begin());
            from = it->from;
        }
        const bool wasLocalAdd = left == "local-add" || right == "local-add";
        if (!keep || left.empty() || !same || localAdd() != wasLocalAdd) {
            left = localAdd() ? "local-add" : p4() ? "have" : "head";
            right = "work";
            if (!p4() && change() && change()->staged && !change()->unstaged) right = "index";
        }
        bottom = 0;
        branches = false;
        comparison.reset();
        log.clear();
        list.reset();
        if (!path.empty()) submit({.kind = Kind::History, .provider = repo.provider, .path = path, .offline = offline});
    }
    void inspect(std::string id) {
        if (busy()) return;
        inspecting = id;
        list.reset();
        Request request{.kind = Kind::Inspect, .provider = Provider::Perforce};
        request.list.id = std::move(id);
        submit(std::move(request));
    }
    // Parse the server description once per inspection, never on a timer.
    void showChange(Changelist&& change) {
        list = std::move(change);
        review = 0;
        swarmStatus.clear();
        auto id = SwarmReview::id(list->description);
        comments.inspect(id);
        reviewTag = !id.empty() || SwarmReview::requested(list->description);
        if (!list->reviewChange.empty())
            swarmStatus = "Review copy CL " + list->reviewChange;
        else if (!id.empty())
            swarmStatus = "Swarm review #" + id;
        else if (list->shelved && reviewTag)
            swarmStatus = "Swarm review pending confirmation";
        canRequestReview = swarmStatus.empty() && SwarmReview::canRequest(*list);
    }
    // Keep the selected file, scroll offset and comparison when another
    // draft is applied. Indices can move as newly opened files appear.
    void updateChanges(Snapshot next) {
        auto found = std::ranges::find(next.changes, path, &Change::path);
        std::optional<std::size_t> index;
        if (found != next.changes.end()) index = std::size_t(found - next.changes.begin());
        const bool changed = current.has_value() != index.has_value() ||
                             (index && (change()->stamp != found->stamp || change()->from != found->from ||
                                        change()->status != found->status));
        repo = std::move(next);
        retainSelection(selected, repo);
        checked = PerforceSelection::checked(repo, selected);
        const int saved = top;
        visible();
        top = saved;
        current = index;
        if (!changed && !path.empty()) return;
        if (path.empty() && !repo.changes.empty()) path = repo.changes.front().path;
        if (drafts.open) current.reset();
        else if (!path.empty()) select(path, true);
    }
    void receive() {
        auto done = job.take();
        if (!done) {
            const bool idle = p4() && !busy() && !closing && !confirm && !menu.active() && !filtering && !setup.active();
            const bool update = p4() && applied.due(OfflineEdits::appliedRevision(), connection.checking()) &&
                                idle && !project && !list && !draftReview && unverified.empty();
            if (update) {
                // A successful transfer can arrive during reconnect backoff.
                connection.cancel();
                connection.start();
            }
            done = connection.poll(root, idle);
            if (update && connection.checking()) applied.started();
            if (!done) return;
            const bool transferred = applied.finished();
            if (!done->state) {
                if (transferred) offline = true;
                // Do not replace the visible diff or an actionable error on a retry.
                if (!failed) message = std::move(done->error);
                return;
            }
            if (transferred && !offline && !locked && !project && !list && unverified.empty()) {
                updateChanges(std::move(*done->state));
                return;
            }
            OfflineEdits::refreshAccess();
            if (project) {
                offline = false;
                if (!failed) message.clear();
                // Never replace a submitted comparison with working files.
                return;
            }
            pending = Kind::Probe;
            failed = false;
            message.clear();
        }
        for (const auto& file : done->reload) files->written(file);
        if (!done->backup.empty()) recovery = textPath(done->backup);
        if (closing && Request::writes(pending) &&
            (!done->error.empty() || !done->backup.empty() || done->refreshNeeded))
            closing = false;
        if (closing) {
            active = false;
            return;
        }
        const bool checkedDrafts = pending == Kind::Files && draftReview.has_value();
        if (checkedDrafts || !done->error.empty()) draftReview.reset();
        if (done->state) {
            repo = std::move(*done->state);
            offline = done->offline;
            locked = false;
            if (pending == Kind::Probe || pending == Kind::Refresh || pending == Kind::Sync || checkedDrafts)
                retainSelection(selected, repo);
            else
                selected.clear();
            checked = PerforceSelection::checked(repo, selected);
            current.reset();
            if (!list) comparison.reset();
            auto savedTop = top;
            visible();
            if (pending == Kind::Probe || checkedDrafts) top = savedTop;
            if (path.empty() && !repo.changes.empty() && pending != Kind::Sync) path = repo.changes.front().path;
        }
        if (project && p4() && !done->offline && done->error.empty()) offline = false;
        if (done->offline) {
            offline = true;
            if (p4()) connection.start(pending == Kind::Refresh);
        }
        if (done->refreshNeeded) locked = true;
        if (!done->warning.empty()) message = std::move(done->warning);
        else if (checkedDrafts && done->error.empty()) message = "Checkout complete. Review applied drafts in Changes.";
        if (done->list) {
            showChange(std::move(*done->list));
            if (pending == Kind::Create) description.clear();
            if (!unverified.empty() &&
                ((pending == Kind::Inspect && inspecting == unverified) || pending == Kind::Publish)) {
                if (!LocalArchive(root).matchesDelivery(*list)) {
                    locked = true;
                    problem("Different Perforce workspace or change. Verify the original server and CL " + unverified);
                    return;
                }
                if (LocalArchive(root).deliveryConfirmed(*list)) {
                    if (auto s = LocalArchive(root).recordDelivery(""); s)
                        unverified.clear();
                    else
                        problem(s.error());
                }
            }
        }
        if (!done->error.empty()) {
            quick = {};
            if (Request::writes(pending) || pending == Kind::Refresh || pending == Kind::Probe)
                locked = true;
            if (pending == Kind::Apply || pending == Kind::Create)
                done->error += "  (" + std::to_string(done->completed) + " confirmed. Refresh before continuing.)";
            if (pending == Kind::Publish) done->error = "Verify CL " + unverified + " before retrying. " + done->error;
            if (p4() && (locked || pending == Kind::Inspect || pending == Kind::SyncPreview)) {
                offline = true;
                connection.start(pending != Kind::Inspect && pending != Kind::SyncPreview);
            }
            // Reconnection probes and the following history/diff reads must not
            // erase an actionable failure before it can be read or copied.
            if (p4() && (Request::writes(pending) || pending == Kind::Inspect || pending == Kind::SyncPreview))
                writeError = done->error;
            problem(std::move(done->error));
            if (pending == Kind::History && !closing) compare();
            return;
        }
        if (pending == Kind::SyncPreview && done->incoming) {
            auto& plan = *done->incoming;
            if (offline) connection.start();
            if (plan.files.empty()) {
                message = plan.change.empty() ? "No submitted files mapped to " + plan.client + "."
                                              : plan.client + " is up to date at CL " + plan.change + ".";
                return;
            }
            incoming.prepare(plan, root, *files);
            reviewError.clear();
            confirm.emplace(Request{.kind = Kind::Sync, .provider = Provider::Perforce, .sync = std::move(plan)});
        } else if (pending == Kind::Sync) {
            if (!message.empty()) return;
            message = "Synced " + std::to_string(done->reload.size()) + " files to CL " + done->synced + ".";
        } else if (pending == Kind::Probe && draftReview) {
            reviewDrafts();
        } else if (pending == Kind::Probe && quick != FileAction::None) {
            auto action = std::exchange(quick, {});
            if (!unverified.empty()) return inspect(unverified);
            reviewFiles(action);
        } else if (pending == Kind::FindIgnored) {
            if (done->changes.empty()) return problem("No opened adds match the current Perforce ignore rules.");
            reviewRequest({.kind = Kind::Files, .provider = Provider::Perforce,
                           .selected = std::move(done->changes), .operation = FileAction::Unopen});
        } else if (pending == Kind::Move && list) {
            if (!done->refreshNeeded) message = "Updated CL " + list->id + ". Review all files before publishing.";
        } else if (project) {
            if (auto request = project->receive(pending, *done)) submit(std::move(*request));
        } else if (pending == Kind::History) {
            log = std::move(done->history);
            compare();
        } else if (pending == Kind::Compare) {
            comparison = std::move(done->comparison);
            localOriginal = done->localOriginal;
        } else if (pending == Kind::Refresh || pending == Kind::Apply || pending == Kind::Probe ||
                   pending == Kind::Move || pending == Kind::Files) {
            auto status = std::move(message);
            if (!unverified.empty() && p4() && !offline)
                inspect(unverified);
            else if (pending == Kind::Probe && list && !list->submitted && !list->shelved)
                inspect(list->id);
            else if (!drafts.open && (pending != Kind::Probe || !list))
                select(path, true);
            message = std::move(status);
        }
    }
    bool deliveryReady() const {
        return p4() && !busy() && !locked && !offline && unverified.empty();
    }
    Status checkReview(const Request& request) const {
        if (request.kind == Kind::Publish) {
            if (!deliveryReady()) return fail("Verify the last delivery and refresh Perforce before publishing.");
            if (request.publish == Publish::Review && !SwarmReview::canRequest(request.list))
                return fail("Refresh this changelist before requesting a Swarm review.");
            if (request.publish != Publish::Review && reviewTag)
                return fail("Remove the Swarm review tag before using Shelve or Submit.");
        }
        if (auto s = FileReview::check(request, root, *files); !s) return s;
        if (draftReview) {
            auto s = draftReview->check(request, OfflineEdits::draftRevision(),
                                         [&](const auto& file) { return draftAccess(file); });
            if (!s) return s;
            if (!OfflineEdits::sameWorkspace(root) || draftReview->revision != OfflineEdits::draftRevision())
                return fail("Drafts or workspace changed. Cancel and review drafts again.");
        } else if (request.provider == Provider::Perforce) {
            for (const auto& item : request.selected) {
                const auto access = draftAccess(item.path);
                if (access.syncing) return fail("Automatic checkout is in progress for " + item.path);
                if (request.opensForEdit() && access.reason == AccessReason::Pending)
                    return fail("Resolve the conflict in Drafts before checking out " + item.path);
            }
        }
        return {};
    }
    void reviewRequest(Request request) {
        if (auto s = checkReview(request); !s) return problem(s.error());
        describing = request.kind == Kind::Create;
        filtering = false;
        reviewError.clear();
        review = 0;
        testsPassed = false;
        if (autoCheck && request.kind == Kind::Publish && request.publish == Publish::Review &&
            !request.list.shelved && root == Editor::project.root && !Editor::project.build.empty())
            startTests();
        confirm = std::move(request);
    }
    SaveCheckout draftAccess(const std::string& name) const {
        auto file = root / revisionPath(name);
        return OfflineEdits::drafted(file) ? OfflineEdits::access(file) : SaveCheckout{};
    }
    void reviewDrafts() {
        draftReview->revision = OfflineEdits::draftRevision();
        auto request = draftReview->prepare(repo, [&](const auto& file) { return draftAccess(file); });
        if (!request) problem(request.error());
        else reviewRequest(std::move(*request));
        if (!confirm) draftReview.reset();
    }
    void checkoutDrafts(std::span<const Path> paths) {
        if (busy() || !p4() || !unverified.empty() || paths.empty()) return;
        auto& batch = draftReview.emplace();
        batch.session = OfflineEdits::sessionToken();
        for (const auto& file : paths) batch.paths.insert(textPath(file));
        // A read-only probe can lead to a review, never directly to a write.
        if (offline || locked) submit({.kind = Kind::Probe, .provider = Provider::Perforce});
        else reviewDrafts();
    }
    void reviewFiles(FileAction action, const Changelist* target = nullptr) {
        if (busy() || locked || offline || !unverified.empty()) return problem("Refresh Perforce before continuing");
        if (action == FileAction::Compare && targets.size() == 1) return select(*targets.begin());
        if (action == FileAction::Review) {
            auto id = PerforceSelection::checked(repo, targets).review;
            if (!id.empty()) inspect(id);
            return;
        }
        auto request = FileReview::prepare(repo, targets, action, target);
        if (!request) return problem(request.error());
        if (request->kind == Kind::FindIgnored) return submit(std::move(*request));
        reviewRequest(std::move(*request));
    }
    void showMenu(int x, int y, const std::string& file) {
        filtering = false;
        targets.clear();
        if (!selected.empty() && (file.empty() || selected.contains(file))) targets = selected;
        else if (!file.empty()) targets.insert(file);
        else if (!path.empty()) targets.insert(path);
        menu.open(x,y);
    }
    void ask(Action action, bool prepare = false) {
        Request request{.kind = prepare ? Kind::Create : Kind::Apply,
                        .provider = repo.provider,
                        .offline = offline,
                        .action = action};
        for (const auto& item : repo.changes) {
            if (selected.empty() ? item.path != path : !selected.contains(item.path)) continue;
            if (!prepare && action == Action::Reconcile && !item.needsReconcile()) continue;
            request.selected.push_back(item);
        }
        if (request.selected.empty() && !path.empty() && action == Action::Edit) request.selected.push_back({path});
        if (request.selected.empty()) return;
        if (prepare && std::ranges::any_of(request.selected, &Change::numbered))
            return problem("Review the existing numbered changelist separately");
        reviewRequest(std::move(request));
    }
    void send(Publish action) {
        Request request{.kind = Kind::Publish, .provider = repo.provider};
        request.list = *list;
        request.publish = action;
        // A saved shelf is a server snapshot. Its depot paths must never
        // enter the list of local files or the workspace checkout checks.
        if (action != Publish::Review || !list->shelved) {
            for (size_t i = 0; i < list->paths.size(); ++i) {
                auto& file = list->paths[i];
                request.selected.push_back({file, i < list->actions.size() ? list->actions[i] : ""});
            }
        }
        reviewRequest(std::move(request));
    }
    void dialog(Surface& ui, const std::vector<TextInput::Input>& events, bool escape) {
        auto& q = *confirm;
        if (q.kind == Kind::Sync) {
            const auto choice = incoming.draw(ui, *q.sync, reviewError, escape);
            if (choice == SyncReview::Choice::Wait) return;
            if (choice == SyncReview::Choice::Apply) {
                if (auto s = checkReview(q); !s) {
                    reviewError = s.error();
                    return;
                }
                project.reset();
                list.reset();
                comparison.reset();
                drafts.open = false;
                log.clear();
                current.reset();
                path.clear();
                submit(std::move(q));
            }
            confirm.reset();
            return;
        }
        auto box = Box{std::max(12, (ui.width - 740) / 2), std::max(10, (ui.height - 440) / 2),
                       std::min(ui.width - 24, 740), std::min(ui.height - 20, 440)};
        auto [x, y, w, h] = box;
        ui.fill(box, Palette::panel);
        ui.outline(box, Palette::border);
        const bool swarm = q.kind == Kind::Publish && q.publish == Publish::Review;
        const bool savedShelf = swarm && q.list.shelved;
        const auto count = savedShelf ? q.list.shelf.size() : q.selected.size();
        std::string title;
        if (draftReview)
            title = "Check out and apply local drafts";
        else if (swarm)
            title = std::string(savedShelf ? "Swarm review of shelf in CL " : "Swarm review of CL ") + q.list.id;
        else if (q.kind == Kind::Publish)
            title = std::string(q.publish == Publish::Submit ? "Submit" : "Shelve") + " CL " + q.list.id;
        else if (q.kind == Kind::Files || q.kind == Kind::Move)
            title = FileReview::title(q);
        else if (q.kind == Kind::Create)
            title = "Prepare a numbered changelist";
        else if (q.action == Action::Edit)
            title = "Open for edit";
        else if (q.action == Action::Reconcile)
            title = "Reconcile selected workspace files";
        else
            title = q.action == Action::Stage ? "Stage files" : "Unstage files";
        ui.text({x + 14, y + 8, w - 28, 28}, title + "    /    " + std::to_string(count) +
                (count == 1 ? " file" : " files"), Palette::heading);
        if (describing) {
            typeString(description, events);
            ui.fill({x + 14, y + 44, w - 28, 30}, Palette::inset);
            ui.text({x + 22, y + 46, w - 44, 26}, description.empty() ? "Describe this change..." : description,
                    Palette::text);
        } else
            ui.text({x + 14, y + 42, w - 28, 30},
                    draftReview ? "Checkout applies the saved drafts. Shelve and Submit are separate actions."
                    : q.kind == Kind::Publish ? std::string_view(q.list.description) : FileReview::detail(q),
                    Palette::text);
        if (swarm)
            ui.text({x + 14, y + 73, w - 28, 23},
                    savedShelf ? "Only the saved shelf will be copied. Local files are excluded."
                               : "The listed open files will be shelved from your workspace.",
                    Palette::heading);
        const int extra = swarm ? 25 : 0;
        Box area{x + 14, y + 82 + extra, w - 28, h - 175 - extra};
        int end = scroll(ui, area, review, int(count), 23);
        for (int i = review; i < end; ++i) {
            if (savedShelf) {
                const auto& file = q.list.shelf[i];
                const int line = area.y + (i - review) * 23;
                ui.text({area.x, line, 102, 23}, file.action, statusColor(file.action));
                ui.text({area.x + 104, line, area.w - 116, 23}, tail(file.depot, area.w - 116));
                continue;
            }
            const auto& c = q.selected[i];
            auto prefix = c.changelist.empty() ? "" : "CL " + c.changelist + "  ";
            ui.text({area.x, area.y + (i - review) * 23, area.w - 12, 23},
                    draftReview ? c.path : prefix + c.status + "    " + c.path,
                    c.status == "delete" ? Palette::warning : Palette::text);
        }
        const auto skipped = draftReview ? draftReview->paths.size() - q.selected.size() : 0;
        const auto draftNotice = skipped ? std::to_string(skipped) + " skipped. Already processing or unavailable."
                                         : "If the working file has changed, your draft will stay separate.";
        ui.text({x + 14, y + h - 86, w - 30, 30},
                !reviewError.empty() ? std::string_view(reviewError)
                : draftReview ? std::string_view(draftNotice)
                : savedShelf ? "Create a copy on the server in a new CL with #review. Nothing will be submitted."
                : swarm ? "Create a shelf with #review on this CL. Nothing will be submitted."
                : q.kind == Kind::Publish ? "This sends files to Perforce. Check the changelist and the file list."
                : q.operation == FileAction::Revert ? "This replaces local work. A recovery copy is required before reverting."
                : q.operation == FileAction::Exclusive ? "This changes the file type. Use Lock submit for a temporary lock."
                : describing            ? "Reconcile these files and create a pending change. Review before publishing."
                                        : "Review the selection before confirming.",
                reviewError.empty() ? Palette::warning : Palette::error);
        if (swarm && !savedShelf && root == Editor::project.root && !Editor::project.build.empty()) {
            // A stored shelf may differ from this workspace. Never present a local
            // test result as verification of a server snapshot.
            if (localTests.valid() && localTests.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
                auto result = localTests.get();
                testsPassed = bool(result);
                reviewError = result ? "" : result.error() + ". See Build / Test Runner.";
            }
            if (ui.button({x+12,y+h-43,162,30}, localTests.valid() ? "Stop tests" :
                          testsPassed ? "CTest passed" : "Run local CTest",testsPassed)) {
                if (localTests.valid()) cancelTests.request_stop();
                else startTests();
            }
            if (localTests.valid()) {
                if (escape) cancelTests.request_stop();
                ui.text({x+183,y+h-43,w-200,30},"Testing this build. Review the files again before sending.");
                return;
            }
            if (w >= 570 && ui.button({x+180,y+h-43,112,30}, "Auto CTest",autoCheck)) {
                autoCheck=!autoCheck;
                if (autoCheck && !testsPassed) startTests();
                return;
            }
        }
        if (escape || ui.button({x + w - 262, y + h - 43, 95, 30}, "Cancel")) {
            confirm.reset();
            draftReview.reset();
            describing = false;
            return;
        }
        if (ui.button({x + w - 158, y + h - 43, 144, 30},
                      draftReview ? "Check out"
                      : swarm ? "Request review"
                      : q.kind == Kind::Publish ? (q.publish == Publish::Submit ? "Submit" : "Shelve")
                      : q.operation == FileAction::Revert ? "Back up + revert" : "Confirm", true,
                      swarm ? count && deliveryReady() && canRequestReview
                            : !describing || description.find_first_not_of(" \t") != std::string::npos)) {
            if (auto s = checkReview(q); !s) {
                reviewError = s.error();
                return;
            }
            if (describing) q.description = description;
            describing = false;
            if (q.kind == Kind::Publish) {
                if (auto s = LocalArchive(root).recordDelivery(q.list.id, &q.list, q.publish); !s) {
                    confirm.reset();
                    problem(s.error());
                    return;
                }
                unverified = q.list.id;
            }
            if (q.kind == Kind::Files || q.kind == Kind::Move) list.reset();
            submit(std::move(q));
            confirm.reset();
        }
    }
    void showDrafts(const Path& relative = {}) {
        project.reset();
        filtering = false;
        drafts.focus(relative);
    }
    void toolbar(Surface& ui, bool escape) {
        int width = ui.width;
        ui.fill({0, 0, width, 44}, Palette::panel);
        const bool compact = p4() && width < 1090;
        ui.text({12, 6, compact ? 42 : 126, 30}, compact ? "VCS" : "Version Control", Palette::heading);
        int start = compact ? 58 : 144;
        auto nextBox = [&](int size, int gap = 5) {
            Box box{start, 8, size, 28};
            start += size + gap;
            return box;
        };
        const auto gitTab = nextBox(compact ? 48 : 56);
        const auto p4Tab = nextBox(compact ? 86 : 93, 10);
        if (auto next = providerTabs(ui, repo.provider, gitTab, p4Tab, !busy())) {
            refresh(*next);
            return;
        }
        if (ui.button(nextBox(compact ? 82 : 100), busy() ? "Cancel" : "Refresh")) {
            if (busy())
                job.cancel();
            else if (project)
                showHistory();
            else
                refresh(repo.provider);
        }
        if (p4() && ui.button(nextBox(compact ? 100 : 116, 10), "Get Latest", false,
                              !busy() && unverified.empty())) {
            filtering = false;
            if (project) project->blur();
            submit({.kind = Kind::SyncPreview, .provider = Provider::Perforce});
        }
        if (ui.button(nextBox(compact ? 82 : 91), "Changes", !project && !drafts.open, !busy())) {
            if (project) refresh(repo.provider);
            else if (drafts.open) {
                drafts.open = false;
                // Keep the current snapshot and checked rows. If a probe or
                // checkout replaced the snapshot, rebuild only the inspector.
                if (!current && !path.empty() && !list) select(path, true);
            }
        }
        if (ui.button(nextBox(compact ? 81 : 143), compact ? "History" : "Project history",
                      bool(project), !busy()) && !project) {
            drafts.open = false;
            showHistory();
        }
        if (ui.button(nextBox(compact ? 74 : 88), "Setup...", false, !busy() && unverified.empty())) {
            connection.cancel();
            filtering = false;
            if (project) project->blur();
            setup.open(root, repo.provider);
        }
        if (p4()) {
            if (ui.button(nextBox(compact ? 94 : 110), "Drafts " + std::to_string(drafts.count()),
                          drafts.open, !busy())) showDrafts();
        }
        const char* state = connection.checking() ? "Checking server  /  " : offline ? "Local  /  " : "";
        if (width > start + 106) ui.text({start, 7, width - start - 106, 28}, state + repo.branch,
                offline ? Palette::warning : Palette::text);
        if (escape || ui.button({width - 91, 8, 82, 28}, "Close")) {
            connection.cancel();
            if (busy()) {
                closing = true;
                job.cancel();
            } else
                active = false;
        }
    }
    void sidebar(Surface& ui, Box area, const std::vector<TextInput::Input>& events) {
        auto [x, y, w, h] = area;
        ui.fill(area, Palette::panel);
        int mid = y + h / 2;
        Box field{x + 7, y + 6, w - 83, 25};
        if (ui.mouse.pressed) filtering = ui.hover(field);
        if (filtering) {
            auto n = filter.size();
            typeString(filter, events);
            if (filter.size() != n) visible();
        }
        ui.fill(field, Palette::inset);
        if (filtering) ui.outline(field, Palette::accent);
        ui.text({field.x + 5, field.y, field.w - 8, 25}, filter.empty() ? "Filter changes..." : filter,
                filter.empty() ? Palette::muted : Palette::text);
        if (ui.button({x + w - 71, y + 6, 64, 25}, selected.empty() ? "All" : "Clear", false, !busy())) {
            if (!selected.empty())
                selected.clear();
            else
                for (auto i : shown)
                    selected.insert(repo.changes[i].path);
            checked = PerforceSelection::checked(repo, selected);
        }
        Box entries{x + 4, y + 37, w - 8, mid - y - 40};
        if (const auto count = p4() ? OfflineEdits::draftCount() : 0) {
            if (ui.button({x + 7, entries.y, w - 14, 27}, "Review local drafts    " + std::to_string(count)))
                showDrafts(revisionPath(path));
            entries.y += 33;
            entries.h -= 33;
        }
        auto end = scroll(ui, entries, top, int(shown.size()), 25);
        if (shown.empty())
            ui.text({x + 10, entries.y + 4, w - 20, 26}, busy() ? "Reading changes..." : "No matching changes",
                    Palette::muted);
        for (int i = top; i < end; ++i) {
            const auto& c = repo.changes[shown[i]];
            int row = entries.y + 25 * (i - top);
            if (ui.button({x + 6, row, 25, 23}, selected.contains(c.path) ? "x" : " ", selected.contains(c.path),
                          !busy())) {
                if (!selected.erase(c.path)) selected.insert(c.path);
                checked = PerforceSelection::checked(repo, selected);
            }
            Box line{x + 35, row, w - 52, 23};
            if (c.path == path || ui.hover(line)) ui.fill(line, c.path == path ? Palette::selection : Palette::hover);
            if (!busy() && ui.click(line)) select(c.path);
            if (p4() && !busy() && ui.hover(line) && (ui.gestures.pressed & RightButton))
                showMenu(int(ui.mouse.x), int(ui.mouse.y), c.path);
            auto tag = c.status;
            if (!c.changelist.empty()) tag += " " + (c.changelist == "default" ? "*" : c.changelist);
            if (c.exclusive) tag += " +l";
            if (c.locked) tag += " L";
            ui.text({x + 38, row, p4() ? 86 : 27, 23}, tag, statusColor(c.status));
            int lead = p4() ? 126 : 69;
            ui.text({x + lead, row, w - lead - 18, 23}, tail(c.path, w - lead - 18));
        }
        if (ui.button({x + 6, mid + 3, 110, 26}, "History", !branches, !busy())) {
            branches = false;
            bottom = 0;
        }
        if (ui.button({x + 120, mid + 3, w - 126, 26}, p4() ? "Changelists" : "Branches", branches, !busy())) {
            branches = true;
            bottom = 0;
        }
        Box records{x + 5, mid + 34, w - 10, h - (mid - y) - 38};
        auto n = branches ? repo.branches.size() : log.size();
        if (!n)
            ui.text({x + 10, records.y, w - 20, 25},
                    path.empty() ? "Files > right click > Version Control" : "No history available", Palette::muted);
        int stop = scroll(ui, records, bottom, int(n), 49);
        for (int i = bottom; i < stop; ++i) {
            int row = records.y + (i - bottom) * 49;
            if (branches && p4()) {
                auto& label = repo.branches[i];
                if (ui.button({x + 6, row, w - 24, 40}, label, false, !busy() && !offline && label != "CL default")) {
                    auto space = label.find(' ', 3);
                    inspect(label.substr(3, space - 3));
                }
                continue;
            }
            const auto& id = branches ? repo.branches[i] : log[i].id;
            if (ui.button({x + 6, row, 27, 25}, "A", id == left, !busy() && !path.empty())) {
                left = id;
                list.reset();
                compare();
            }
            if (ui.button({x + 36, row, 27, 25}, "B", id == right, !busy() && !path.empty())) {
                right = id;
                list.reset();
                compare();
            }
            auto label = branches ? id : shortId(id) + "  " + log[i].author + "  " + log[i].date;
            ui.text({x + 69, row, w - 90, 25}, label, Palette::heading);
            if (!branches) ui.text({x + 10, row + 23, w - 26, 22}, log[i].message, Palette::muted);
        }
    }
    void delivery(Surface& ui, Box area, Window* window) {
        if (comments.open) return comments.draw(ui, area, window, root);
        auto [x, y, w, h] = area;
        auto& cl = *list;
        ui.fill(area, Palette::inset);
        ui.text({x + 14, y + 12, w - (comments.available() ? 240 : 130), 28},
                "CL " + cl.id + "   /   " + cl.owner + " @ " + cl.client +
                    (cl.submitted ? "   Submitted"
                     : cl.shelved ? "   Shelved"
                                  : "   Pending"),
                Palette::heading);
        if (comments.available() && ui.button({x+w-211,y+10,105,28},"Comments",false,!busy())) {
            comments.show();
            return;
        }
        if (ui.button({x + w - 98, y + 10, 86, 28}, "Back", false, !busy())) {
            list.reset();
            select(path, true);
            return;
        }
        ui.text({x + 14, y + 44, w - 28, 30}, cl.description);
        const int opened = int(cl.paths.size());
        int pathsTop = y + 85;
        if (!cl.submitted || !swarmStatus.empty()) {
            const bool copy = !cl.reviewChange.empty();
            const bool link = !cl.swarmUrl.empty();
            const int line = pathsTop - 8;
            const int room = w - 120 - 94 * (int(copy) + int(link));
            const bool wrap = room < 242;
            const int controls = line + (wrap ? 32 : 0);
            const bool readable = !busy() && !offline;
            if (ui.button({x + w - 98, controls, 86, 28}, "Refresh", false, readable)) {
                inspect(cl.id);
                return;
            }
            if (link && ui.button({x + w - 192, controls, 86, 28}, "Copy link", false, window && !busy())) {
                if (auto s = window->setClipboardText(cl.swarmUrl); !s) problem(s.error());
                else {
                    message = "Swarm link copied.";
                    failed = false;
                }
            }
            if (!swarmStatus.empty()) {
                ui.text({x + 14, line, wrap ? w - 28 : room, 28}, swarmStatus, Palette::heading);
                if (copy && ui.button({x + w - (link ? 286 : 192), controls, 86, 28}, "View CL", false, readable)) {
                    inspect(cl.reviewChange);
                    return;
                }
            } else {
                const bool hasFiles = cl.shelved ? !cl.shelf.empty() : !cl.paths.empty();
                if (ui.button({x + 12, line, 150, 28}, "Swarm review...", false,
                              deliveryReady() && hasFiles && canRequestReview))
                    send(Publish::Review);
                if (room >= 290)
                    ui.text({x + 174, line, room - 160, 28},
                            cl.shelved ? "Saved shelf only" : "Open files", Palette::muted);
            }
            pathsTop += wrap ? 64 : 32;
            if (reviewTag && !cl.submitted && !cl.shelved) {
                ui.text({x + 14, pathsTop - 5, w - 28, 23},
                        "Remove the review tag to use Shelve or Submit.", Palette::warning);
                pathsTop += 26;
            }
        }
        Box paths{x + 12, pathsTop, w - 24, y + h - pathsTop - 67};
        const int rows = opened + (cl.shelved ? 1 + int(cl.shelf.size()) : 0);
        int end = scroll(ui, paths, review, rows, 25);
        for (int i = review; i < end; ++i) {
            Box b{paths.x, paths.y + (i - review) * 25, paths.w - 14, 24};
            if (i == opened) {
                ui.text(b, "Shelved depot files    " + std::to_string(cl.shelf.size()) + "    /    Read only",
                        Palette::heading);
                continue;
            }
            if (i > opened) {
                const auto& file = cl.shelf[i - opened - 1];
                ui.text({b.x, b.y, 102, b.h}, file.action, statusColor(file.action));
                ui.text({b.x + 104, b.y, b.w - 104, b.h}, tail(file.depot, b.w - 104));
                continue;
            }
            if (ui.hover(b)) ui.fill(b, Palette::hover);
            if (cl.shelved) ui.text({b.x, b.y, 102, b.h}, "Open", Palette::heading);
            const int inset = cl.shelved ? 104 : 0;
            ui.text({b.x + inset, b.y, b.w - inset, b.h}, cl.paths[i]);
            if (ui.click(b) && !busy()) {
                auto file = cl.paths[i];
                select(file);
                return;
            }
        }
        if (!unverified.empty()) {
            ui.text({x + 12, y + h - 51, w - 188, 38}, "Last delivery needs verification. No automatic retry.",
                    Palette::warning);
            if (ui.button({x + w - 176, y + h - 47, 166, 30}, "Acknowledge", false,
                          !busy() && inspecting == unverified && cl.id == unverified && !offline && !locked)) {
                if (auto s = LocalArchive(root).recordDelivery(""); s)
                    unverified.clear();
                else
                    problem(s.error());
            }
        } else if (cl.shelved || cl.submitted)
            ui.text({x + 14, y + h - 49, w - 20, 28},
                    cl.submitted ? "Submitted"
                                 : "Read-only shelf    " + std::to_string(cl.shelf.size()) +
                                   "    /    Open in workspace    " + std::to_string(opened),
                    Palette::success);
        else {
            const bool ok = deliveryReady();
            const int width = std::min(120, (w - 78) / 4);
            int next = x + 12;
            auto button = [&](int size, const char* label, bool enabled) {
                const Box box{next, y + h - 47, size, 30};
                next += size + 8;
                return ui.button(box, label, false, ok && enabled);
            };
            if (button(width, "Shelve...", opened && !reviewTag)) send(Publish::Shelve);
            if (button(width, "Submit...", opened && !reviewTag)) send(Publish::Submit);
            if (button(width + 42, "Add selected...", !selected.empty())) {
                targets = selected;
                reviewFiles(FileAction::None, &cl);
            }
            const int menuX = next;
            if (button(width - 12, "Actions...", true)) showMenu(menuX, y + h - 47, {});
        }
    }
    std::string revisionLabel(const std::string& id) const {
        return localOriginal && id == "have" ? "Local original" : shortId(id);
    }
    void inspector(Surface& ui, GameFrame& frame, Box area, Window* window) {
        auto [x, y, w, h] = area;
        ui.fill({x, y, w, 103}, Palette::panel);
        if (list) {
            delivery(ui, area, window);
            return;
        }
        ui.text({x + 10, y + 2, w - 16, 27},
                path.empty() ? "Choose a file in Changes or use Files > Version Control" : path, Palette::heading);
        int pos = x + 8;
        auto choice = [&](const char* label, std::string a, std::string b, int width) {
            if (ui.button({pos, y + 32, width, 26}, label, left == a && right == b, !busy() && !path.empty())) {
                left = a;
                right = b;
                compare();
            }
            pos += width + 5;
        };
        if (p4()) {
            if (localAdd())
                choice("New file", "local-add", "work", 117);
            else
                choice("Have / Work", "have", "work", 117);
            choice("Head / Work", "head", "work", 117);
            choice("Have / Head", "have", "head", 117);
        } else {
            choice("Head / Work", "head", "work", 117);
            choice("Index / Work", "index", "work", 117);
            choice("Head / Index", "head", "index", 117);
        }
        if (ui.button({pos, y + 32, 70, 26}, "Swap", false, !busy() && !path.empty())) {
            std::swap(left, right);
            compare();
        }
        if (ui.button({pos + 75, y + 32, 78, 26}, "Work B", right == "work", !busy() && !path.empty())) {
            right = "work";
            compare();
        }
        if (!path.empty())
            sides(ui, {x + 10, y + 64, w - 20, 30}, revisionLabel(left), revisionLabel(right),
                  comparison ? std::string_view(comparison->sizes()) : std::string_view{});
        Box body{x, y + 103, w, h - 146};
        if (comparison)
            comparison->draw(ui, frame, body);
        else {
            ui.fill(body, Palette::inset);
            ui.text({x + 12, y + 113, w - 22, 29},
                    busy()    ? "Loading..."
                    : offline ? "Local view. Cached revisions only."
                              : "Select A and B in History to compare revisions",
                    Palette::muted);
        }
        int bar = y + h - 43;
        ui.fill({x, bar, w, 43}, Palette::panel);
        int count = int(selected.size());
        ui.text({x + 8, bar + 7, 146, 28},
                count ? std::to_string(count) + " selected" : std::to_string(shown.size()) + " changes",
                Palette::heading);
        auto c = change();
        bool ready = !busy() && !locked && unverified.empty() && (c || count);
        if (p4()) {
            if (ui.button({x + 462, bar + 7, 110, 28}, "Actions...", false, !busy()))
                showMenu(x + 462, bar + 7, {});
            const bool reconcile = count ? checked.reconcile : c && c->needsReconcile();
            if (count ? !checked.review.empty() : c && c->numbered()) {
                const auto& id = count ? checked.review : c->changelist;
                if (ui.button({x + 156, bar + 7, 170, 28}, "Review CL " + id, false, ready && !offline))
                    inspect(id);
            } else if (ui.button({x + 156, bar + 7, 170, 28}, "Prepare change...", false, ready))
                ask(Action::Reconcile, true);
            if (c || count) {
                if (ui.button({x + 332, bar + 7, 122, 28}, "Reconcile...", false, ready && !offline && reconcile))
                    ask(Action::Reconcile);
            } else {
                const auto access = draftAccess(path);
                if (ui.button({x + 332, bar + 7, 122, 28}, access.syncing ? "Checking out..." : "Edit...", false,
                              !busy() && !offline && !locked && !path.empty() && AccessHint::canCheckout(access)))
                    ask(Action::Edit);
            }
        } else {
            if (ui.button({x + 156, bar + 7, 106, 28}, "Stage...", false, ready && (count || c->unstaged)))
                ask(Action::Stage);
            if (ui.button({x + 268, bar + 7, 106, 28}, "Unstage...", false, ready && (count || c->staged)))
                ask(Action::Unstage);
        }
    }
    void content(Surface& ui, const std::vector<TextInput::Input>& events, Window* window, float dt, GameFrame& frame) {
        if (!active) return;
        bool escape = window && window->isKeyPressed(Key::Escape);
        if (ui.width < 880 || ui.height < 430) {
            ui.fill({0, 0, ui.width, ui.height}, Palette::inset);
            ui.text({15, 50, ui.width - 30, 28}, "Enlarge the window for Version Control", Palette::warning);
            if (escape || ui.button({10, 8, 80, 28}, "Close")) {
                if (setup.writing()) return;
                job.cancel();
                closing = true;
                if (!busy()) active = false;
            }
            return;
        }
        if (setup.active()) {
            if (auto provider = setup.draw(ui, events, window)) {
                // A new remote or client can use the same provider and path.
                // Selections, revisions and staging state belong to the old one.
                repo = {};
                selected.clear();
                current.reset();
                path.clear();
                filter.clear();
                refresh(*provider);
            } else if (!setup.active() && p4() && offline) connection.start();
            return;
        }
        if (confirm) {
            ui.fill({0, 0, ui.width, ui.height}, Palette::inset);
            dialog(ui, events, escape);
            return;
        }
        if (escape && list && comments.open) {
            comments.open = false;
            escape = false;
        }
        if (escape && project && project->typing()) {
            project->blur();
            escape = false;
        }
        if (escape && filtering) {
            filtering = false;
            escape = false;
        }
        toolbar(ui, escape);
        if (!active || setup.active()) return;
        int width = std::clamp(ui.width / 4, 294, 430);
        const Box pane{0, 45, width, ui.height - 82};
        const Box view{width + 1, 45, ui.width - width - 1, ui.height - 82};
        if (drafts.open && p4()) {
            drafts.draw(ui, frame, pane, view, window, root, busy() || !unverified.empty(),
                        [&](auto paths) { checkoutDrafts(paths); });
        } else if (project) {
            project->draw(ui, frame, pane, view, events, busy(), [&](Request request) { submit(std::move(request)); });
        } else {
            sidebar(ui, pane, events);
            inspector(ui, frame, view, window);
        }
        int y = ui.height - 36;
        ui.fill({0, y, ui.width, 36}, Palette::panel);
        elapsed += dt;
        std::string info;
        if (!writeError.empty()) {
            const bool backup = !recovery.empty();
            ui.text({10, y + 3, ui.width - (backup ? 264 : 142), 30}, writeError, Palette::error);
            if (backup && ui.button({ui.width - 246, y + 4, 116, 28}, "Copy path", false, window != nullptr))
                (void)window->setClipboardText(recovery);
            if (ui.button({ui.width - 124, y + 4, 114, 28}, "Copy error", false, window != nullptr))
                (void)window->setClipboardText(writeError);
            return;
        }
        if (!recovery.empty()) {
            ui.text({10, y + 3, ui.width - 208, 30}, "Revert backup: " + recovery, Palette::heading);
            if (ui.button({ui.width - 190, y + 4, 113, 28}, "Copy path", false, window != nullptr))
                (void)window->setClipboardText(recovery);
            if (ui.button({ui.width - 72, y + 4, 62, 28}, "OK")) recovery.clear();
            return;
        }
        if (busy())
            info = (closing                    ? "Stopping"
                    : draftReview && pending == Kind::Probe ? "Checking Perforce"
                    : draftReview && pending == Kind::Files ? "Checking out local drafts"
                    : pending == Kind::Publish ? "Sending"
                    : pending == Kind::SyncPreview ? "Checking for incoming files"
                    : pending == Kind::Sync ? "Syncing project files"
                    : pending == Kind::Apply || pending == Kind::Create
                        ? "Processing files   " + std::to_string(job.completed()) + " complete"
                        : "Reading changes") +
                   std::string("    ") + std::to_string(int(elapsed)) + " s";
        else if (!message.empty())
            info = message;
        else if (project)
            info = "Set A and B to compare the project. Click a revision to compare it with the next older entry.";
        else if (!unverified.empty())
            info = "Checking the last operation on CL " + unverified;
        else if (drafts.open)
            info = offline ? "Drafts are saved locally. Checkout resumes when Perforce reconnects."
                           : "Checkout runs automatically on save. Use Check out or Check out all to retry manually.";
        else if (offline)
            info = "Working locally. Server status updates automatically.";
        else if (p4())
            info = "Check files, then Changelists > Add selected or Prepare change.  * default   L submit lock   +l exclusive";
        else
            info = "Compare two revisions with A and B. Stage and Unstage change the Git index only.";
        ui.text({10, y + 3, ui.width - 20, 30}, info,
                failed                           ? Palette::error
                : offline || !unverified.empty() ? Palette::warning
                                                 : Palette::text);
    }
    void draw(Surface& ui, const std::vector<TextInput::Input>& events, Window* window, float dt, GameFrame& frame) {
        receive();
        const bool modal = menu.active();
        const auto mouse = ui.mouse;
        const auto gestures = ui.gestures;
        if (modal) {
            ui.mouse = {};
            ui.gestures = {};
        }
        content(ui, events, modal ? nullptr : window, dt, frame);
        if (menu.active()) {
            ui.mouse = mouse;
            ui.gestures = gestures;
            if (!modal) ui.mouse.pressed = false;
            const bool syncing = OfflineEdits::draftCount() && std::ranges::any_of(targets, [&](const auto& file) {
                return draftAccess(file).syncing;
            });
            const bool ready = !busy() && !offline && !locked && !syncing && unverified.empty();
            const bool draft = targets.size() == 1 && OfflineEdits::drafted(root / revisionPath(*targets.begin()));
            auto result = menu.draw(ui, modal ? window : nullptr,
                {targets.size() == 1, true, ready, ready && !PerforceSelection::checked(repo, targets).review.empty(),
                 !targets.empty(), draft});
            if (result == FileAction::Drafts) showDrafts(revisionPath(*targets.begin()));
            else if (result == FileAction::Compare) select(*targets.begin());
            else if (result != FileAction::None) reviewFiles(result);
            ui.mouse = mouse;
        }
    }
};
VersionStudio::VersionStudio() = default;
VersionStudio::~VersionStudio() = default;
Status VersionStudio::open(const Path& root, const Path& file, StudioFiles& files, FileIntent intent) {
    if (!canRetarget()) return fail("Finish the current Version Control operation first");
    std::error_code ec;
    if (root.empty() || !std::filesystem::is_directory(root, ec) || ec)
        return fail("Open a project before using Version Control");
    auto valid = [&](const Path& path) {
        auto key = path.lexically_relative(root);
        return path.lexically_normal() == path && cli::safe(root, textPath(key));
    };
    if (!file.empty() && !valid(file)) return fail("Invalid project file");
    if (intent.action != FileAction::None && intent.paths.empty() && !file.empty())
        intent.paths.push_back(file);
    const bool showDrafts = intent.action == FileAction::Drafts;
    if ((intent.action == FileAction::Compare && intent.paths.size() != 1) ||
        (intent.action == FileAction::None && !intent.paths.empty()) ||
        (!showDrafts && intent.action != FileAction::None && intent.action != FileAction::IgnoredAdds &&
         intent.paths.empty()) ||
        (!file.empty() && !intent.paths.empty() && !std::ranges::contains(intent.paths, file)))
        return fail("Invalid project selection");
    auto next = std::make_unique<State>();
    auto& state = *next;
    state.root = root;
    state.files = &files;
    for (const auto& selected : intent.paths) {
        if (!valid(selected)) return fail("Invalid project selection");
        state.targets.insert(textPath(selected.lexically_relative(root)));
    }
    if (!file.empty()) state.path = textPath(file.lexically_relative(root));
    else if (!intent.paths.empty()) state.path = textPath(intent.paths.front().lexically_relative(root));
    if (showDrafts && active() && state_->root == root && state_->p4()) {
        state_->files = &files;
        state_->showDrafts(revisionPath(state.path));
        return {};
    }
    state.unverified = LocalArchive(root).delivery();
    state_ = std::move(next);
    if (showDrafts) {
        state.showDrafts(revisionPath(state.path));
        state.refresh(Provider::Perforce);
        return {};
    }
    if (intent.action != FileAction::None && intent.action != FileAction::Compare) {
        state.repo.provider = Provider::Perforce;
        state.quick = intent.action;
        state.submit({.kind = Kind::Probe, .provider = Provider::Perforce});
        return {};
    }
    const bool git = state.unverified.empty() && !OfflineEdits::bound(root) &&
                     WorkspaceBinding::local(root) == Provider::Git;
    state.refresh(git ? Provider::Git : Provider::Perforce);
    return {};
}
bool VersionStudio::active() const {
    return state_ && state_->active;
}
bool VersionStudio::writing() const {
    return state_ && ((state_->busy() && Request::writes(state_->pending)) || state_->setup.writing());
}
bool VersionStudio::canRetarget() const {
    if (!active()) return !writing();
    const auto& state = *state_;
    return !state.busy() && !state.closing && !state.confirm && !state.setup.active() && !state.menu.active() &&
           state.quick == FileAction::None && state.description.empty() && state.unverified.empty() &&
           state.writeError.empty() && state.recovery.empty() && !typing();
}
void VersionStudio::poll() {
    if (active() && state_->busy()) state_->receive();
}
bool VersionStudio::typing() const {
    return active() && (state_->describing || state_->filtering || state_->setup.typing() ||
                        (state_->project && state_->project->typing()));
}
void VersionStudio::draw(Surface& ui, const std::vector<TextInput::Input>& events, Window* window, float dt,
                         GameFrame& frame) {
    state_->draw(ui, events, window, dt, frame);
}
} // namespace Editor::Vcs
