#pragma once

#include "DraftCheckout.hpp"

namespace Editor::Vcs {
inline Status checkDraftCheckout() {
    using Alpha::Engine::fail;
    Snapshot repo{Provider::Perforce};
    repo.changes = {{"changed", "edit"}, {"opened", "edit", {}, true}, {"new", "add"},
                    {"gone", "delete"}, {"pair", "edit", "old"}, {"unrelated", "edit"}};
    std::stop_source session;
    DraftCheckout batch{{"original", "changed", "opened", "new", "gone", "pair", "old", "conflict",
                         "locked", "unmapped", "stale", "applied", "syncing"}, session.get_token(), 42};
    bool conflict{}, syncing{};
    auto access = [&](const std::string& path) {
        SaveCheckout file{.path = path, .state = SaveState::Draft, .localSave = true};
        file.syncing = path == "syncing" || (syncing && path == "original");
        if (path == "conflict" || (conflict && path == "original")) file.reason = AccessReason::Pending;
        else if (path == "locked") file.reason = AccessReason::Locked;
        else if (path == "unmapped") file.reason = AccessReason::Mapping;
        else if (path == "stale") file.reason = AccessReason::Outdated;
        else if (path == "applied") file.state = SaveState::Open;
        else if (path == "changed") file.reason = AccessReason::Checkout;
        return file;
    };
    auto request = batch.prepare(repo, access);
    if (!request || request->kind != Request::Kind::Files || request->operation != FileAction::Checkout ||
        request->selected.size() != 2 || request->selected[0].path != "changed" ||
        request->selected[1].path != "original" || !batch.check(*request, 42, access) ||
        batch.check(*request, 43, access))
        return fail("Draft checkout changed its scope or accepted a stale review");
    conflict = true;
    if (batch.check(*request, 42, access)) return fail("Conflict appeared during draft review");
    batch.paths = {"original"};
    if (batch.prepare(repo, access)) return fail("Draft conflict allowed a checkout");
    conflict = false;
    auto single = batch.prepare(repo, access);
    if (!single || single->selected.size() != 1 || single->selected.front().path != "original" ||
        !batch.check(*single, 42, access))
        return fail("Cannot check out a draft outside Changes");
    syncing = true;
    if (batch.check(*single, 42, access) || batch.prepare(repo, access) ||
        DraftCheckout::blocked(access("original")) != "Checking out...")
        return fail("Manual and automatic checkout overlapped");
    syncing = false;
    session.request_stop();
    if (batch.check(*single, 42, access) || batch.prepare(repo, access))
        return fail("Draft checkout survived a workspace switch");
    using namespace std::chrono_literals;
    DraftRefresh refresh(7);
    const auto start = std::chrono::steady_clock::now();
    if (refresh.due(7, false, start) || refresh.due(8, false, start) ||
        refresh.due(9, false, start + 200ms) || refresh.due(9, false, start + 500ms) ||
        !refresh.due(9, false, start + 700ms))
        return fail("Multiple draft transfers did not coalesce");
    refresh.started();
    if (refresh.due(10, true, start + 800ms) || !refresh.finished() ||
        !refresh.due(10, false, start + 1300ms))
        return fail("A probe acknowledged a draft applied after it started");
    refresh.started();
    if (!refresh.due(10, false, start + 1400ms)) return fail("Cancellation lost a draft update");
    refresh.started();
    if (!refresh.finished() || refresh.finished() || refresh.due(10, false, start + 5s))
        return fail("A completed draft update triggered another refresh");
    return {};
}
} // namespace Editor::Vcs
