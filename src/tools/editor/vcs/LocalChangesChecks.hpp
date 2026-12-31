#pragma once
#include "LocalChanges.hpp"
#include <barrier>
#include <chrono>
#include <thread>

namespace Editor::Vcs {
// Entirely isolated from the current workspace, user cache and Perforce CLI.
inline Status checkLocalChanges() {
    namespace fs = std::filesystem;
    using Alpha::Engine::fail;
    using Alpha::Engine::writeDocumentFile;
    std::error_code ec;
    auto temp = fs::temp_directory_path(ec);
    if (ec) return fail("Cannot locate test folder");
    auto dir = temp / ("alpha-vcs-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!fs::create_directory(dir, ec)) return fail("Cannot create local comparison fixture");
    struct Cleanup {
        fs::path dir;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(dir, ec);
        }
    } cleanup{dir};
    auto root = dir / "work";
    auto write = [&](const fs::path& file, std::string_view contents) {
        fs::create_directories((root / file).parent_path(), ec);
        return !ec && bool(writeDocumentFile(root / file, contents));
    };
    if (!write("source.hpp", "first") || !write("remove.txt", "x") || !write("pending.txt", "edit") ||
        !write("checked out.cpp", "in CL"))
        return fail("Cannot create worktree files");
    const auto cache = dir / "cache";
    LocalArchive archive(root, cache);
    LocalChanges client(root, archive);
    auto initial = client.refresh();
    if (!initial || !initial->changes.empty() || initial->branch != "Local" || archive.snapshot())
        return fail("Offline initialization invented a depot revision");
    if (!write("source.hpp", "working edit") || client.refresh().value_or(Snapshot{}).changes.size() != 1)
        return fail("Missed an edit before the first connection");

    Snapshot server{Provider::Perforce,
                    "test-client",
                    {
                        {"pending.txt", "edit", {}, false, true, {}, "old-command"},
                        {"checked out.cpp", "edit", {}, true, false, "123"},
                        {"old.txt", "delete", {}, false, true},
                    },
                    {"CL default", "CL 123  test"}};

    // Race startup against a connected panel in a cache with no baseline.
    // Either read order is valid. A late local scan must not overwrite the
    // connected snapshot, including its pending entries and CL labels.
    LocalArchive shared(root, dir / "shared");
    auto race = [&](auto&& first, auto&& second) -> Status {
        std::barrier start(2);
        Status workerResult;
        std::jthread worker([&] {
            start.arrive_and_wait();
            workerResult = first(LocalChanges(root, shared));
        });
        start.arrive_and_wait();
        auto result = second(LocalChanges(root, shared));
        worker.join();
        if (!workerResult) return workerResult;
        return result;
    };
    auto offline = [](const LocalChanges& changes) -> Status {
        auto state = changes.refresh();
        if (!state) return fail(state.error());
        return {};
    };
    auto panel = [&](const LocalChanges& changes) { return changes.connected(server); };
    if (auto s = race(offline, panel); !s) return s;
    auto merged = LocalChanges(root, shared).refresh();
    if (!merged || merged->branch != server.branch || merged->branches != server.branches ||
        merged->changes.size() != server.changes.size())
        return fail("Background scan replaced the server baseline");
    Snapshot other{Provider::Perforce, "other-client"};
    if (auto s = race(panel, [&](const LocalChanges& scan) { return scan.connected(other); }); !s) return s;
    auto persisted = shared.snapshot();
    auto concurrent = LocalChanges(root, shared).refresh();
    if (!concurrent || !persisted || persisted->branch != concurrent->branch ||
        persisted->changes.size() != concurrent->changes.size())
        return fail("Concurrent Perforce publications mixed local and server snapshots");

    LocalArchive legacy(root, dir / "legacy");
    if (auto s = legacy.store(server); !s) return s;
    auto recovered = LocalChanges(root, legacy).refresh();
    if (!recovered || !std::ranges::any_of(recovered->changes, [](const Change& change) {
            return change.path == "checked out.cpp" && change.staged && !change.unstaged && change.changelist == "123";
        }))
        return fail("Recovered archive lost the opened changelist");

    if (auto s = client.connected(server); !s) return s;
    if (!archive.snapshot() || !write("source.hpp", "edited after reconnect") || !write("new file.lua", "local") ||
        !fs::remove(root / "remove.txt", ec) || !write(".git/HEAD", "ignored") || !write("build/out", "ignored") ||
        !write("external/dependency/file", "ignored") || !write("cache/data", "ignored") ||
        !write("backups/bak", "ignored") || !write("src/.cache/a", "ignored") ||
        !write("source.hpp.tmp-127-42", "unfinished save"))
        return fail("Cannot set up offline edits");
#if defined(__linux__)
    fs::create_directory_symlink(cache, root / "linked", ec);
    if (ec) return fail("Cannot create ignored link");
#endif
    for (int i = 0; i < 2; ++i) {
        auto state = LocalChanges(root, LocalArchive(root, cache)).refresh();
        if (!state) return fail(state.error());
        auto expected = [&](std::string_view name, std::string_view status, bool opened = false) {
            auto it = std::ranges::find(state->changes, name, &Change::path);
            return it != state->changes.end() && it->status == status && it->staged == opened &&
                   it->unstaged != opened && it->stamp.empty() && (!opened || it->changelist == "123");
        };
        if (state->branch != server.branch || state->branches != server.branches || state->changes.size() != 6 ||
            !expected("source.hpp", "edit") || !expected("new file.lua", "add") || !expected("remove.txt", "delete") ||
            !expected("pending.txt", "edit") || !expected("checked out.cpp", "edit", true) ||
            !expected("old.txt", "delete"))
            return fail("Local changes lost pending Perforce entries or scanned ignored paths");
    }
    if (!write("source.hpp", "working edit") || !write("remove.txt", "x") || !fs::remove(root / "new file.lua", ec))
        return fail("Cannot restore local files");
    if (client.refresh().value_or(Snapshot{}).changes.size() != 3)
        return fail("Restoring original contents should clear only local changes");
    std::stop_source stop;
    stop.request_stop();
    LocalChanges cancelled(root, archive, stop.get_token());
    Snapshot clean{Provider::Perforce, "test-client"};
    if (cancelled.refresh() || cancelled.connected(clean) || client.refresh().value_or(Snapshot{}).changes.size() != 3)
        return fail("Cancelled status replaced the local baseline");
    if (auto s = client.connected(clean); !s) return s;
    auto reset = client.refresh();
    if (!reset || !reset->changes.empty() || !writeDocumentFile(archive.revisions() / "worktree-v1", "partial") ||
        client.refresh())
        return fail("Incomplete offline data treated as a clean workspace");
    auto baseline = [&](const std::string& records) {
        return writeDocumentFile(archive.revisions() / "worktree-v1", AssetFingerprint::hash(records) + records);
    };
    if (!baseline("\"client\" 0 2 0\n\"z.txt\" 1 2 \"\"\n\"a.txt\" 3 4 \"\"\n") || !client.refresh())
        return fail("Unordered worktree records were rejected");
    if (!baseline("\"client\" 0 2 0\n\"z.txt\" 1 2 \"\"\n\"z.txt\" 3 4 \"\"\n") || client.refresh())
        return fail("Duplicate worktree paths were accepted");
    return {};
}
} // namespace Editor::Vcs
