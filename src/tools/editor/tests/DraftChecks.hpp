#pragma once
#include "CodeDocument.hpp"
#include "vcs/AccessHint.hpp"
#include "vcs/DraftSync.hpp"
#include "vcs/FileReview.hpp"
#include "asset_editor/StudioFiles.hpp"
#include <atomic>

namespace Editor::Vcs {
// Keep the network request in flight across two saves. The final result must
// use the latest bytes and must not issue a second command for the same file.
inline Status checkSlowCheckout(const std::filesystem::path& root) {
    using namespace Alpha::Engine;
    using namespace std::chrono_literals;
    struct Server {
        std::atomic<bool> entered{}, resume{};
        std::atomic<unsigned> edits{};
        std::stop_token stop;
        Result<std::vector<SaveCheckout>> editAccess(std::span<const std::string> paths) {
            std::vector<SaveCheckout> result;
            for (auto& path : paths)
                result.push_back({path, SaveState::Blocked, {}, false, AccessReason::Checkout});
            return result;
        }
        Status checkout(std::span<const Change> batch, Checkout mode) {
            ++edits;
            if (mode != Checkout::Edit || batch.size() != 1 || batch.front().path != "slow.lua")
                return fail("Unexpected checkout");
            entered = true;
            while (!resume && !stop.stop_requested()) std::this_thread::sleep_for(1ms);
            return {};
        }
    } server;
    auto wait = [](auto predicate) {
        const auto deadline = std::chrono::steady_clock::now() + 3s;
        while (!predicate()) {
            if (std::chrono::steady_clock::now() >= deadline) return false;
            std::this_thread::sleep_for(1ms);
        }
        return true;
    };
    const auto path = root / "slow.lua";
    if (!createDocumentFile(path, "base") || !OfflineEdits::write(path, "base", "first"))
        return fail("Cannot prepare offline save for automatic checkout");
    const auto revision = OfflineEdits::appliedRevision();
    auto worker = OfflineEdits::startAccess(root, [&](const auto& paths, std::stop_token stop) {
        server.stop = stop;
        return DraftSync{root}.sync(server, paths, stop);
    });
    if (!wait([&] { return server.entered.load(); })) return fail("No automatic checkout after opening project");
    OfflineEdits::CheckoutBatch manual(OfflineEdits::sessionToken());
    const auto access = OfflineEdits::access(path);
    if (!access.syncing || !OfflineEdits::editable(access) || AccessHint::canCheckout(access) ||
        manual.claim("slow.lua") || !OfflineEdits::write(path, "first", "last") ||
        OfflineEdits::read(path) != "last" || readDocumentFile(path) != "base")
        return fail("A slow checkout blocked saving, caused a second checkout or wrote prematurely");
    server.resume = true;
    if (!wait([] { return !OfflineEdits::checkingAccess(); }) || server.edits != 1 ||
        OfflineEdits::drafted(path) || readDocumentFile(path) != "last" ||
        OfflineEdits::appliedRevision() != revision + 1)
        return fail("Automatic checkout did not apply the last saved version exactly once");
    return {};
}

inline Status checkDraftWorkflow(const std::filesystem::path& root, const std::filesystem::path& cache) {
    using namespace Alpha::Engine;
    using namespace std::chrono_literals;
    const auto file = root / "draft.lua";
    const auto peer = root / "other.lua";
    constexpr auto source = "\xef\xbb\xbfreturn 1\r\n";
    constexpr auto changed = "\xef\xbb\xbf-- note\r\nreturn 1\r\n";
    if (!createDocumentFile(file, source) || !createDocumentFile(peer, "peer"))
        return fail("Cannot create draft workflow fixture");
    std::atomic<SaveState> state{SaveState::Offline};
    std::atomic<bool> add{};
    auto query = [&](const auto& paths, auto) -> Result<std::vector<SaveCheckout>> {
        std::vector<SaveCheckout> results;
        for (const auto& path : paths)
            results.push_back({.path=path, .state=state.load(), .added=add.load()});
        return results;
    };
    auto wait = [] {
        const auto end = std::chrono::steady_clock::now() + 3s;
        while (OfflineEdits::checkingAccess()) {
            if (std::chrono::steady_clock::now() >= end) return false;
            std::this_thread::sleep_for(1ms);
        }
        return true;
    };
    {
        auto worker = OfflineEdits::startAccess(root, query);
        CodeDocument code;
        if (!code.open(file) || !code.editable() || OfflineEdits::drafted(file))
            return fail("Opening a document must let the user type immediately without creating a draft");
        code.replace("-- note\n");
        if (!code.write() || !wait() || code.dirty() || !OfflineEdits::drafted(file) ||
            OfflineEdits::read(file) != changed || readDocumentFile(file) != source ||
            !AccessHint::help(OfflineEdits::access(file)).contains("submit") ||
            OfflineEdits::checkTarget(root, file)) return fail("Code draft leaked into the working tree");
        RevisionJob diff;
        diff.submit(root, {.kind=Request::Kind::Compare, .provider=Provider::Perforce, .path="draft.lua",
                           .a="work", .b="draft", .offline=true});
        const auto end = std::chrono::steady_clock::now() + 3s;
        std::optional<Response> result;
        while (!(result = diff.take()) && std::chrono::steady_clock::now() < end)
            std::this_thread::sleep_for(1ms);
        if (!result || !result->comparison || result->comparison->sizes().contains("Identical"))
            return fail("Offline comparison did not show the local draft");
        Request lock{.kind=Request::Kind::Files, .provider=Provider::Perforce,
                     .selected={{.path="draft.lua", .status="add", .staged=true}}, .operation=FileAction::Lock};
        if (lock.checkDrafts(root)) return fail("Lock on a pending add could apply a draft");
        lock.selected.front().status = "edit";
        if (!lock.checkDrafts(root)) return fail("Check out and lock was blocked by a draft");
        Request publish{.kind=Request::Kind::Publish, .provider=Provider::Perforce};
        publish.list.paths = {"draft.lua"};
        StudioFiles files;
        for (auto delivery : {Publish::Shelve, Publish::Submit}) {
            publish.publish = delivery;
            if (FileReview::check(publish, root, files)) return fail("Publishing a draft was allowed");
        }
        const ProjectChange changes[]{{file, changed, "next"}, {peer, "peer", "new"}};
        auto cancel = [](void* context, ProjectChangePhase phase, size_t n, size_t) {
            if (phase == ProjectChangePhase::Write && n == 1)
                static_cast<std::stop_source*>(context)->request_stop();
        };
        std::stop_source stop;
        if (ProjectChanges::commit(root, changes, ProjectChangeDirection::Replace, stop.get_token(), cancel, &stop) ||
            OfflineEdits::read(file) != changed || OfflineEdits::drafted(peer) || readDocumentFile(peer) != "peer")
            return fail("Cancelled batch left partial drafts");
    }
    const auto previous = OfflineEdits::sessionToken();
    OfflineEdits::release();
    if (!OfflineEdits::enabled(root, cache)) return fail("Lost Perforce draft binding");
    const std::string paths[]{"draft.lua"};
    if (OfflineEdits::confirmOpened(paths, root, previous) || readDocumentFile(file) != source)
        return fail("Stale checkout applied a draft after rebinding");
    CodeDocument reopened;
    if (!reopened.open(file) || reopened.text != "-- note\nreturn 1\n" || !reopened.editable())
        return fail("Code draft lost after restart");
    state = SaveState::Blocked;
    auto worker = OfflineEdits::startAccess(root, query);
    if (!wait() || !OfflineEdits::drafted(file)) return fail("Reconnect applied a draft without checkout");
    add = true;
    state = SaveState::Open;
    OfflineEdits::refreshAccess();
    if (!wait() || readDocumentFile(file) != source) return fail("An open for add was mistaken for edit");
    add = false;
    if (!writeDocumentFile(file, "external")) return fail("External update fixture");
    OfflineEdits::refreshAccess();
    if (!wait() || OfflineEdits::access(file).reason != AccessReason::Pending ||
        readDocumentFile(file) != "external" || OfflineEdits::read(file) != changed)
        return fail("Checkout overwrote a conflicting working copy");
    if (!writeDocumentFile(file, source)) return fail("Restore base fixture");
    OfflineEdits::refreshAccess();
    if (!wait() || OfflineEdits::draftMode(file) || readDocumentFile(file) != changed)
        return fail("Confirmed external edit did not promote the draft");
    reopened.replace("-- live\n");
    if (!reopened.write() || readDocumentFile(file) != "\xef\xbb\xbf-- live\r\n-- note\r\nreturn 1\r\n")
        return fail("Open code document lost its baseline after checkout");
    return {};
}
} // namespace Editor::Vcs
