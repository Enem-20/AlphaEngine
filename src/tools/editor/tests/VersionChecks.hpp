#pragma once
#include "vcs/ImageDiffChecks.hpp"
#include "vcs/ModelDiffChecks.hpp"
#include "vcs/RepositoryChecks.hpp"
#include "vcs/LocalChangesChecks.hpp"
#include "vcs/OfflineEditsChecks.hpp"
#include "vcs/EditAccessChecks.hpp"
#include "vcs/DraftCheckoutChecks.hpp"
#include "vcs/RevisionJob.hpp"
#include "vcs/ProjectReview.hpp"
#include "vcs/TextDiffChecks.hpp"
#include "vcs/RepositorySetupChecks.hpp"
#include "vcs/RepositorySetup.hpp"
#include "vcs/VersionStudio.hpp"
#include "vcs/WorkspaceBinding.hpp"
#include "vcs/AccessHint.hpp"
#include "vcs/FileReview.hpp"
#include "vcs/RevertBackup.hpp"
#include "vcs/SyncReview.hpp"
#include "vcs/SwarmReview.hpp"
#include "vcs/SwarmCommentsChecks.hpp"

namespace Editor::Vcs {
inline Status checkProjectReview() {
    using Kind = Request::Kind;
    ProjectReview review;
    auto runtime = Alpha::Engine::Runtime::create(Alpha::Engine::Config{.workers = 1, .headless = true});
    if (!runtime) return fail(runtime.error());
    Surface ui(*runtime);
    DropdownList suggestions;
    suggestions.open(0);
    suggestions.navigate(Key::Down, 6, 8);
    suggestions.navigate(Key::Down, 6, 8);
    if (suggestions.highlighted() != 2) return fail("Lost queued navigation before Enter");
    for (auto provider : {Provider::Git, Provider::Perforce}) {
        ui.begin(nullptr);
        ui.mouse.inside = ui.mouse.pressed = true;
        ui.mouse.x = provider == Provider::Git ? 2 : 82;
        ui.mouse.y = 5;
        constexpr Box git{0, 0, 70, 24}, perforce{80, 0, 90, 24};
        if (providerTabs(ui, provider, git, perforce, true))
            return fail("Clicking the current provider must preserve history and filters");
        auto other = provider == Provider::Git ? Provider::Perforce : Provider::Git;
        if (providerTabs(ui, other, git, perforce, true) != provider)
            return fail("Could not switch provider");
        if (auto s = ui.finish(); !s) return s;
    }
    GameFrame frame;
    {
        SyncReview incoming;
        SyncPlan plan{.client = "client", .change = "31", .stream = "//game/Main",
                      .files = {{"src/Move.cpp", "update", "2", "//game/Main/src/Move.cpp", {}, "1"}}};
        StudioFiles files;
        auto clickSync = [&](SyncReview::Choice expected, bool escape = false, std::string_view error = {}) -> Status {
            ui.begin(nullptr);
            ui.width = 880;
            ui.height = 430;
            ui.mouse.inside = ui.mouse.pressed = true;
            ui.mouse.x = 790;
            ui.mouse.y = 384;
            const auto result = incoming.draw(ui, plan, error, escape);
            if (auto s = ui.finish(); !s) return s;
            if (result != expected) return fail("Incorrect Get Latest confirmation state");
            return {};
        };
        incoming.prepare(plan, {}, files);
        if (auto s = clickSync(SyncReview::Choice::Wait); !s) return s;
        if (auto s = clickSync(SyncReview::Choice::Apply); !s) return s;
        if (auto s = clickSync(SyncReview::Choice::Cancel, true); !s) return s;
        // A submitted addition may already be present locally. Neither
        // match should be counted as a write to the working file.
        plan.files.push_back({"src/Match.cpp", "add", "1", "//game/Main/src/Match.cpp", {}, {}, "27", true});
        plan.files.push_back({"src/Copy.cpp", "update", "3", "//game/Main/src/Copy.cpp", {}, "1", {}, true});
        const auto reviewed = plan;
        incoming.prepare(plan, {}, files);
        if (auto s = clickSync(SyncReview::Choice::Wait); !s) return s;
        auto labels = [&](std::string_view part) {
            unsigned count{};
            runtime->each<UI::Text, UI::RectTransform>([&](const UI::Text& text, const UI::RectTransform& box) {
                if (box.visible && text.text.contains(part)) ++count;
            });
            return count;
        };
        if (!labels("0 new") || !labels("1 updated") || !labels("2 matched") ||
            !labels("Keep local") || !labels("Clear the open action in CL 27") ||
            !labels("Update Have only") || !labels("contents and all shelves stay unchanged"))
            return fail("Get Latest did not distinguish matching files from ordinary updates");
        if (auto s = clickSync(SyncReview::Choice::Wait, false, "Workspace changed"); !s) return s;
        if (auto s = clickSync(SyncReview::Choice::Cancel, true); !s) return s;
        if (plan != reviewed || plan.blocked()) return fail("Preview or cancellation altered the reviewed plan");
        incoming.prepare(plan, {}, files);
        if (auto s = clickSync(SyncReview::Choice::Wait); !s) return s;
        if (auto s = clickSync(SyncReview::Choice::Apply); !s) return s;
        plan.files[1].openedChange = "28";
        if (plan == reviewed) return fail("Get Latest accepted a different open changelist");
        plan.files[1].openedChange = "27";
        plan.files[2].matched = false;
        if (plan == reviewed) return fail("Get Latest silently changed a metadata update to a file write");
        plan = reviewed;
        files.modified = [](const auto& path) { return path.filename() == "Match.cpp"; };
        files.inUse = [](const auto& path) { return path.filename() == "Copy.cpp"; };
        incoming.prepare(plan, {}, files);
        if (!plan.blocked() || !plan.files[0].conflict.empty() || !plan.files[1].conflict.contains("unsaved") ||
            !plan.files[2].conflict.contains("Close the tool"))
            return fail("Get Latest skipped the editor checks for matching files");
        if (auto s = clickSync(SyncReview::Choice::Wait); !s) return s;
        if (auto s = clickSync(SyncReview::Choice::Wait); !s) return s;
    }
    std::optional<Request> clicked;
    auto click = [&](int x, int y) {
        clicked.reset();
        ui.begin(nullptr);
        ui.mouse.inside = ui.mouse.pressed = true;
        ui.mouse.x = float(x);
        ui.mouse.y = float(y);
        review.draw(ui, frame, {0, 45, 300, 500}, {301, 45, 600, 500}, {}, false,
                    [&](Request request) { clicked = std::move(request); });
        return ui.finish();
    };
    for (auto provider : {Provider::Git, Provider::Perforce}) {
        auto first = review.history(provider);
        if (first.kind != Kind::ProjectHistory || first.offset || !first.path.empty() || first.provider != provider)
            return fail("Project history inherited a file filter");
        Response page;
        page.history = {{"newer"}, {"older"}};
        page.hasMore = true;
        auto range = review.receive(Kind::ProjectHistory, page);
        if (!range || range->kind != Kind::ProjectChanges || range->a != "older" || range->b != "newer")
            return fail("Project history opened the wrong pair");
        auto more = review.nextPage();
        if (more.offset != 2 || more.a != (provider == Provider::Git ? "newer" : "older"))
            return fail("Project history lost its paging cursor");
        Response changes;
        changes.changes = {{"new model.obj", "R", "old model.obj"}, {"wall.png", "D"}};
        auto file = review.receive(Kind::ProjectChanges, changes);
        if (!file || file->kind != Kind::ProjectCompare || file->a != "older" || file->b != "newer" ||
            file->path != "new model.obj" || file->selected.size() != 1 || file->selected.front().from != "old model.obj")
            return fail("Project comparison lost a rename");
        if (auto s = click(100, 365); !s) return s;
        if (!clicked || clicked->kind != Kind::ProjectCompare || clicked->path != "wall.png" ||
            clicked->selected.front().status != "D")
            return fail("File selection in the project history list");
        page.history = {{"oldest"}};
        if (review.receive(Kind::ProjectHistory, page) || review.nextPage().offset != 3)
            return fail("Paging changed an active comparison");
        if (auto s = click(850, 60); !s) return s;
        if (!clicked || clicked->kind != Kind::ProjectChanges || clicked->a != "newer" || clicked->b != "older")
            return fail("Project comparison did not swap sides");
        if (auto s = click(16, 185); !s) return s;
        if (!clicked || clicked->a != "oldest" || clicked->b != "older")
            return fail("Unable to select A from the next page");
        if (auto s = click(52, 90); !s) return s;
        if (!clicked || clicked->a != "oldest" || clicked->b != "newer")
            return fail("Unable to select B from project history");
        if (review.range("same", "same") || review.paired()) return fail("Identical revisions started a diff");
    }
    return {};
}

inline Status checkVersionControl(const std::filesystem::path& root) {
    if (auto s = checkSwarmComments(root / "comment-test"); !s) return s;
    if (auto s = checkRepository(); !s) return s;
    if (auto s = checkProjectReview(); !s) return s;
    if (auto s = checkRepositorySetup(); !s) return s;
    if (auto s = checkTextDiff(); !s) return s;
    if (auto s = checkImageDiff(); !s) return s;
    if (auto s = checkModelDiff(); !s) return s;
    if (auto s = checkLocalChanges(); !s) return s;
    if (auto s = checkDraftCheckout(); !s) return s;
    if (auto s = checkEditAccess(); !s) return s;
    if (auto s = checkOfflineEdits(); !s) return s;
    TextDiff text;
    text.load("a\nb\nc\nd\ne\n", "a\nnew\nb\nc\ne\n");
    if (text.binary() || text.hunks() != 2 || text.removed() != 1 || text.added() != 1)
        return fail("Line comparison lost alignment");
    text.load("a\na\na\n", "a\na\na\n");
    if (text.hunks()) return fail("Repeated unchanged lines");
    text.load(std::string_view("x\0abc", 5), std::string_view("x\0abcd", 6));
    if (!text.binary() || text.hunks() != 1) return fail("Invalid binary comparison");
    LocalArchive cache(root, root.parent_path() / "vcs-cache");
    auto path = "assets/brick 01.png";
    std::string pixels{"x\0y", 3};
    if (auto s = cache.store(path, "have", pixels); !s) return s;
    if (cache.load(path, "head") || cache.load(path, "have").value_or("") != pixels)
        return fail("Offline diff mixed up versions");
    if (!cache.store(path, "head", pixels) || !cache.store(path, "#1", pixels) || !cache.forgetAliases(path) ||
        cache.load(path, "head") || cache.load(path, "have") || cache.load(path, "#1").value_or("") != pixels)
        return fail("Sync must invalidate moving aliases and preserve numbered revisions");
    Changelist sent;
    sent.id = "123";
    sent.owner = "dev";
    sent.client = "machine";
    sent.server = "test";
    sent.paths = {path};
    if (auto s = cache.recordDelivery(sent.id, &sent, Publish::Submit); !s) return s;
    sent.id = "128";
    sent.submitted = true;
    if (!cache.matchesDelivery(sent) || cache.recordDelivery(sent.id, &sent))
        return fail("Renumbered submit did not match its journal");
    sent.client = "other";
    if (cache.matchesDelivery(sent)) return fail("Verified a different workspace");
    if (cache.delivery() != "123" || !cache.recordDelivery("") || !cache.delivery().empty())
        return fail("Missing delivery journal entry");
    {
        Changelist cl{.id = "250", .owner = "artist", .client = "main", .description = "New level",
                      .paths = {path}, .server = "test"};
        if (!SwarmReview::canRequest(cl) || !cache.recordDelivery(cl.id, &cl, Publish::Review) ||
            cache.deliveryConfirmed(cl)) return fail("Incorrect initial Swarm request");
        cl.description += "\n#review";
        if (!SwarmReview::canRequest(cl)) return fail("Cannot reuse an explicit review keyword");
        cl.shelved = true;
        if (!SwarmReview::requested(cl.description) || !cache.matchesDelivery(cl) ||
            !cache.deliveryConfirmed(cl) || SwarmReview::canRequest(cl) ||
            SwarmReview::link("https://example.test/swarm/", cl) != "https://example.test/swarm/changes/250")
            return fail("Swarm request was not distinguished from an assigned review");
        cl.description += "-251";
        if (SwarmReview::id(cl.description) != "251" || !cache.matchesDelivery(cl) ||
            SwarmReview::link("https://example.test/", cl) != "https://example.test/reviews/251" ||
            !SwarmReview::link("https://user:pass@example.test/", cl).empty() ||
            !SwarmReview::link("file:///tmp", cl).empty() || !cache.recordDelivery(""))
            return fail("Swarm review confirmation or link mismatch");
        cl.shelved = false;
        for (auto keyword : {"#review-251", "#review-3x", "#wip", "#append-3", "#replace-3", "#review #review"}) {
            cl.description = std::string("Level ") + keyword;
            if (SwarmReview::canRequest(cl)) return fail("Conflicting Swarm keyword allowed");
        }
        cl.shelved = true;
        cl.description = "Saved level";
        cl.shelf.push_back({"//game/level", "edit", "1", "abc"});
        if (!cache.recordDelivery(cl.id, &cl, Publish::Review) || cache.deliveryConfirmed(cl))
            return fail("An existing shelf was treated as evidence of a new review");
        auto copy = cl;
        copy.id = "252";
        copy.description = SwarmReview::copyDescription(cl);
        copy.paths.clear();
        if (!cache.matchesDelivery(copy) || !cache.deliveryConfirmed(copy) || SwarmReview::canRequest(copy))
            return fail("Review copy did not match the original depot files");
        copy.shelf.front().digest = "different";
        if (cache.matchesDelivery(copy) || !cache.recordDelivery("")) return fail("Accepted a different shelf");
    }
    Snapshot data{Provider::Perforce, "demo"};
    data.changes.push_back({path, "edit", {}, false, true, "default"});
    if (auto s = cache.store(data); !s) return s;
    auto saved = cache.snapshot();
    if (!saved || saved->changes.size() != 1 || saved->changes[0].path != path)
        return fail("Pending snapshot mismatch");
    std::unordered_set<std::string> selected{path, "reverted.txt"};
    retainSelection(selected, *saved);
    if (selected.size() != 1 || !selected.contains(path))
        return fail("Reconnect lost selected paths or selected unrelated changes");
    Snapshot mixed{Provider::Perforce, "test"};
    mixed.changes = {{"open", "edit", {}, true, false, "default"},
                     {"numbered", "add", {}, true, false, "42"},
                     {"fresh", "add", {}, false, true}};
    auto checked = [&](std::unordered_set<std::string> paths) { return PerforceSelection::checked(mixed, paths); };
    Changelist destination{.id = "42"};
    auto move = FileReview::prepare(mixed, {"open", "numbered", "fresh"}, FileAction::None, &destination);
    auto cleanup = FileReview::prepare(mixed, {}, FileAction::IgnoredAdds);
    auto unopened = FileReview::prepare(mixed, {"open","fresh"}, FileAction::Unopen);
    auto checkout = FileReview::prepare(mixed, {"a.cpp","b.cpp"}, FileAction::Checkout);
    if (!move || move->kind != Request::Kind::Move || move->selected.size() != 2 ||
        move->selected[0].path != "open" || move->selected[1].path != "fresh" ||
        !cleanup || cleanup->kind != Request::Kind::FindIgnored || cleanup->selected.size() != 1 ||
        cleanup->selected[0].path != "numbered" || !unopened || unopened->selected.size() != 1 ||
        unopened->selected.front().path != "open" || !checkout || checkout->selected.size() != 2 ||
        FileReview::prepare(mixed, {"fresh"}, FileAction::Revert) ||
        FileReview::prepare(mixed, {"open", "missing"}, FileAction::Revert))
        return fail("Perforce file review targeted the wrong selection");
    for (auto reason : {AccessReason::Checkout, AccessReason::Locked, AccessReason::Mapping,
                        AccessReason::Pending, AccessReason::Outdated}) {
        SaveCheckout access{.state=SaveState::Blocked, .reason=reason};
        if (AccessHint::writable(access) || AccessHint::title(access).empty() || AccessHint::help(access).empty())
            return fail("Read-only state has no actionable Perforce hint");
    }
    if (checked({"open"}).reconcile || checked({"numbered"}).reconcile ||
        checked({"numbered"}).review != "42" || !checked({"open","numbered","fresh"}).reconcile ||
        !checked({"open","numbered"}).review.empty() || mixed.changes[0].needsReconcile())
        return fail("Perforce tried to reconcile an opened file or reviewed the wrong changelist");
    auto error = Alpha::Json::Codec{}.parse(R"({"severity":3,"data":"File not in client view.\n"})");
    if (!error || cli::diagnostic(*error) != "Perforce: File not in client view.")
        return fail("Lost Perforce diagnostic");
    auto blob = cache.revisions() / (AssetFingerprint::hash("file/have/" + std::string(path)) + ".snapshot");
    if (!writeDocumentFile(blob, "broken") || cache.load(path, "have")) return fail("Truncated snapshot accepted");
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    if (ec || !writeDocumentFile(root / "test.txt", "first\n")) return fail("Missing diff input");
    {
        VersionStudio studio;
        StudioFiles files;
        if (!studio.canRetarget() || studio.writing() || studio.open(root, root.parent_path() / "outside", files) ||
            studio.open(root, {}, files, {FileAction::Checkout, {}}) ||
            studio.open(root, {}, files, {FileAction::Compare, {root / "one", root / "two"}}) || studio.active())
            return fail("Invalid Version Control selection replaced the previous state");
        bool draft{};
        files.modified = [&](const auto& file) { return draft && file == root / "test.txt"; };
        Request send{.kind = Request::Kind::Publish, .provider = Provider::Perforce};
        send.list.paths = {"other.txt", "test.txt"};
        Request undo{.kind = Request::Kind::Files, .provider = Provider::Perforce,
                     .selected = {{"test.txt", "edit"}}, .operation = FileAction::Revert};
        Request sync{.kind = Request::Kind::Sync, .provider = Provider::Perforce};
        if (Request::writes(Request::Kind::SyncPreview) || !Request::writes(sync.kind) ||
            FileReview::check(sync, root, files))
            return fail("A sync write requires a reviewed plan");
        sync.sync = SyncPlan{.change = "42", .files = {{"test.txt", "update", "2"}}};
        if (!FileReview::check(send, root, files) || !FileReview::check(undo, root, files) ||
            !FileReview::check(sync, root, files))
            return fail("Review blocked a saved file");
        files.inUse = [&](const auto& file) { return file == root / "test.txt"; };
        if (!FileReview::check(send, root, files) || FileReview::check(undo, root, files) ||
            FileReview::check(sync, root, files))
            return fail("A saved graph tab should allow publishing but prevent replacing its source");
        files.inUse = {};
        draft = true;
        if (FileReview::check(send, root, files) || FileReview::check(undo, root, files) ||
            FileReview::check(sync, root, files))
            return fail("A draft edited after review escaped the confirmation check");
        send.publish = Publish::Review;
        if (FileReview::check(send, root, files)) return fail("Swarm could publish an unsaved working file");
        send.list.shelved = true;
        if (!FileReview::check(send, root, files)) return fail("A shelf review required unrelated local changes");
        sync.sync->files.front().matched = true;
        sync.sync->files.front().openedChange = "27";
        if (FileReview::check(sync, root, files)) return fail("A matching file bypassed the unsaved edit check");
        draft = false;
        const auto storage = root.parent_path() / "sync-drafts";
        if (auto s = OfflineEdits::set(root, true, storage); !s) return s;
        DraftSession::Update update{root / "test.txt", "first\n", "local draft\n"};
        auto saved = OfflineEdits::saveDrafts({&update, 1});
        auto pending = *sync.sync;
        SyncReview{}.prepare(pending, root, files);
        const bool protectedDraft = pending.blocked() && !FileReview::check(sync, root, files) &&
                                    OfflineEdits::read(root / "test.txt") == "local draft\n" &&
                                    readDocumentFile(root / "test.txt") == "first\n";
        if (auto s = OfflineEdits::set(root, false, storage); !s) return s;
        if (!saved || !protectedDraft) return fail("A local draft was not protected during metadata-only sync");
        draft = true;
        undo.operation = FileAction::Checkout;
        if (!FileReview::check(undo, root, files)) return fail("Cannot check out a read-only draft");
    }
    {
        const auto dir = root / "backup-source";
        std::filesystem::create_directories(dir, ec);
        if (ec || !writeDocumentFile(dir / "edited", "contents")) return fail("Cannot create revert input");
        const Change changes[]{{"edited", "edit"}, {"gone", "delete"}, {"new", "add"}};
        const Change unsafe[]{{"../test.txt", "edit"}};
        auto backup = RevertBackup::save(dir, root / "backup-cache", changes);
        if (!backup || readDocumentFile(*backup / "edited") != "contents" ||
            std::filesystem::exists(*backup / "new") || std::filesystem::exists(*backup / "gone") ||
            RevertBackup::save(dir, dir, changes) || RevertBackup::save(dir, root / "backup-cache", unsafe))
            return fail("Restore backup escaped its scope or did not preserve an edit");
    }
    auto nested = root / "git-test" / "game";
    std::filesystem::create_directories(nested, ec);
    if (ec || !writeDocumentFile(nested.parent_path() / ".git", "gitdir: ../worktrees/project") ||
        !writeDocumentFile(nested / "p4test", "P4CLIENT=test-client\n") ||
        WorkspaceBinding::local(nested, "p4test") != Provider::Git)
        return fail("A Git worktree must keep its own permission policy");
    LocalChanges local(root, cache);
    local.initialize();
    if (!writeDocumentFile(root / "added.txt", "external")) return fail("Missing local change");
    local.initialize();
    auto resumed = local.refresh();
    if (!resumed || std::ranges::none_of(resumed->changes, [](const Change& file) {
            return file.status == "add" && file.path == "added.txt";
        }))
        return fail("Startup replaced the baseline of a disconnected workspace");
    RevisionJob job;
    auto compare = [&](Request request, std::string_view expected) -> Status {
        job.submit(root, std::move(request));
        auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        do {
            if (auto answer = job.take()) {
                if (!answer->comparison || !answer->error.empty() || !answer->comparison->sizes().contains(expected))
                    return fail("Local comparison failed: " + answer->error);
                return {};
            }
            std::this_thread::yield();
        } while (std::chrono::steady_clock::now() < until);
        return fail("Comparison worker timed out");
    };
    if (auto s = compare({.kind = Request::Kind::Compare, .provider = Provider::Git, .path = "test.txt",
                          .a = "work", .b = "work"}, "Identical"); !s)
        return s;
    return compare({.kind = Request::Kind::Compare, .provider = Provider::Perforce, .path = "test.txt",
                    .a = "local-add", .b = "work", .offline = true}, "0 B   /   6 B");
}
} // namespace Editor::Vcs
