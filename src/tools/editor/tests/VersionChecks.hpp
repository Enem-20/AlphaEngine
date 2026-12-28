#pragma once
#include "vcs/ImageDiffChecks.hpp"
#include "vcs/ModelDiffChecks.hpp"
#include "vcs/RepositoryChecks.hpp"
#include "vcs/LocalChangesChecks.hpp"
#include "vcs/OfflineEditsChecks.hpp"
#include "vcs/RevisionJob.hpp"
#include "vcs/VersionStudio.hpp"
#include "vcs/WorkspaceBinding.hpp"

namespace Editor::Vcs {
inline Status checkVersionControl(const std::filesystem::path& root) {
    if (auto s = checkRepository(); !s) return s;
    if (auto s = checkImageDiff(); !s) return s;
    if (auto s = checkModelDiff(); !s) return s;
    if (auto s = checkLocalChanges(); !s) return s;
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
    auto blob = cache.folder() / (AssetFingerprint::hash("file/have/" + std::string(path)) + ".snapshot");
    if (!writeDocumentFile(blob, "broken") || cache.load(path, "have")) return fail("Truncated snapshot accepted");
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    if (ec || !writeDocumentFile(root / "test.txt", "first\n")) return fail("Missing diff input");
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
