#pragma once
#include "Repository.hpp"
#include "PendingFiles.hpp"
#include "ProjectHistory.hpp"

namespace Editor::Vcs {
inline Status checkProjectComparison() {
    using Alpha::Engine::fail;
    const project::Depot before{{"one", {"old.txt", "add", "1", "abc", "text"}},
                                {"gone", {"gone.txt", "add", "3", "def", "text"}},
                                {"same", {"same.txt", "edit", "1", "abc", "text"}},
                                {"edit", {"binary.bin", "edit", "2", "def", "binary"}}};
    const project::Depot after{
        {"one", {"old.txt", "move/delete", "2", "", "text"}},  {"new", {"new.txt", "edit", "3", "xyz", "text"}},
        {"via", {"via.txt", "move/delete", "2", "", "text"}},  {"gone", {"gone.txt", "delete", "4", "", "text"}},
        {"added", {"add.txt", "add", "1", "new", "text"}},     {"same", {"same.txt", "edit", "7", "abc", "text"}},
        {"edit", {"binary.bin", "edit", "3", "xyz", "binary"}}};
    // Perforce integrations can arrive out of order, even across a chain
    // of renames with edits. Intermediate files and inverse edits disappear.
    for (bool reverse : {false, true}) {
        auto changes = project::endpoints(before, after, {{31, "via", "new"}, {21, "one", "via"}}, reverse);
        if (changes.size() != 4) return fail("Unexpected project difference count");
        const std::string a = reverse ? "@42" : "@20", b = reverse ? "@20" : "@42";
        unsigned reads{};
        for (const auto& c : changes) {
            auto pair =
                project::compare(c, a, b, [&](const std::string& name, const std::string& id) -> Result<std::string> {
                    ++reads;
                    return name + id;
                });
            if (!pair) return fail(pair.error());
            if (reverse) std::swap(pair->first, pair->second);
            if (c.status == "R") {
                if (pair->first != "old.txt@20" || pair->second != "new.txt@42") return fail("Wrong rename source");
            } else if (c.status == "M") {
                if (pair->first != "binary.bin@20" || pair->second != "binary.bin@42") return fail("Wrong edited file");
            } else if (c.path == "add.txt") {
                if (!pair->first.empty() || pair->second != "add.txt@42") return fail("Wrong new file baseline");
            } else if (pair->first != "gone.txt@20" || !pair->second.empty())
                return fail("Wrong deleted file result");
        }
        if (reads != 6) return fail("Tried to read an absent revision");
    }
    return {};
}
inline Status checkPendingFiles(const std::filesystem::path& root) {
    using cli::fail;
    using pending::Cancel;
    using pending::Plan;
    using Files = std::vector<Change>;
    Changelist target{.id = "233", .stamp = "reviewed", .paths = {"old"}, .actions = {"add"}};
    const Files mixed{{"old", "add", {}, true, false, "233"},
                      {"build/out", "add", {}, true, false, "default", {}, true},
                      {"moved", "edit", {}, true, false, "234", "edit-stamp"},
                      {"new", "add"}, {"edited", "edit"}, {"lost", "delete"}};
    auto plan = Plan::make(root, &target, mixed);
    if (!plan || plan->groups.size() != 4 || !plan->sources.contains("234") ||
        !plan->groups.contains({"reopen", "-c", "233"}) ||
        plan->groups.at({"reopen", "-c", "233"}).front().paths.size() != 2 ||
        !plan->groups.contains({"reconcile", "-a", "-c", "233"}) ||
        !plan->groups.contains({"reconcile", "-e", "-c", "233"}) ||
        !plan->groups.contains({"reconcile", "-d", "-c", "233"}))
        return fail("Perforce file selection included an existing file or lost a pending action");
    auto result = target;
    for (std::size_t i = 1; i < mixed.size(); ++i) {
        result.paths.push_back(mixed[i].path);
        result.actions.push_back(mixed[i].status);
    }
    if (!plan->matches(result) || plan->matches(target)) return fail("Incorrect target changelist verification");
    result.paths[0] = result.paths[1];
    if (plan->matches(result)) return fail("Duplicate path accepted as a valid changelist");
    const auto open = std::span(mixed).subspan(1, 2);
    auto keep = Plan::make(root, Cancel::Keep, open);
    auto restore = Plan::make(root, Cancel::Restore, open);
    if (!keep || !restore || !keep->groups.contains({"revert", "-k", "-c", "234"}) ||
        !restore->groups.contains({"revert", "-c", "234"}) ||
        !restore->groups.contains({"revert", "-k", "-c", "default"}))
        return fail("Unopen or revert can discard local additions");
    target.shelved = true;
    if (Plan::make(root, &target, open) || Plan::make(root, Cancel::Keep, mixed) ||
        Plan::make(root, Cancel::Restore, Files{{"x", "edit", {}, true, false, "default"}}) ||
        Plan::make(root, Cancel::Keep, Files{{"x", "move/add", {}, true, false, "default"}}) ||
        Plan::make(root, Checkout::Edit, Files{{"x"}, {"x"}}) ||
        Plan::make(root, Checkout::LockSubmit, Files{{"unsafe/..."}}))
        return fail("Unsafe pending file operation accepted");
    const Files paths{{"special#@%"}};
    auto checkout = Plan::make(root, Checkout::ExclusiveType, paths);
    if (!checkout || !checkout->groups.contains({"edit", "-t", "+l"}) ||
        !checkout->groups.begin()->second.front().paths.front().ends_with("special%23%40%25") ||
        cli::escape("a*b") != "a%2Ab")
        return fail("Checkout lost the file type or expanded a wildcard");
    return {};
}
// Run without opening the user's repository or making any server requests.
inline Status checkRepository() {
    std::stop_source source;
    source.request_stop();
    Repository cancelled({}, Provider::Auto, source.get_token());
    if (cancelled.verifyWorkspace() || cancelled.status() || cancelled.read("file", "head") ||
        cancelled.history("file") || cancelled.projectHistory() || cancelled.changes("@1", "@2") ||
        cancelled.compare({}, "@1", "@2") || cancelled.apply(Action::Stage, "file") || cancelled.inspect("1") ||
        cancelled.create("Scoped", {}) || cancelled.publish(Publish::Submit, {}) || cancelled.moveTo({}, {}) ||
        cancelled.unopen({}) || cancelled.revert({}) || cancelled.checkout({}, Checkout::Edit) ||
        cancelled.ignoredAdds({}) || cancelled.editAccess({}))
        return Alpha::Engine::fail("Cancelled version control request started");
    std::error_code ec;
    auto folder = std::filesystem::current_path(ec);
    if (ec) return Alpha::Engine::fail("Cannot check project path handling");
    if (Repository(folder, Provider::Git).verifyWorkspace() || Repository({}, Provider::Perforce).verifyWorkspace())
        return Alpha::Engine::fail("Workspace probe ignored project selection");
    for (auto provider : {Provider::Git, Provider::Perforce}) {
        Repository repo(folder, provider);
        const auto id = provider == Provider::Git ? std::string(40, 'a') : std::string("@1");
        if (repo.projectHistory("-c") || repo.changes(id, "--help") ||
            repo.compare(project::difference("x", "R", "../outside"), id, id) ||
            repo.compare(project::difference("../unsafe", "A"), id, id) ||
            repo.compare(project::difference("ok", "A"), "work", id))
            return Alpha::Engine::fail("Unsafe project comparison input");
        if (repo.read("../outside", "work") || repo.history(".git/config") || repo.apply(Action::Add, "../test") ||
            repo.read("invalid", "--help") || repo.read("invalid", std::string("bad\0name", 8)) || repo.inspect("-i") ||
            repo.inspect("default") || repo.create("empty", {}) || repo.publish(Publish::Shelve, {}))
            return Alpha::Engine::fail("Unsafe version control input");
    }
    if (auto s = checkPendingFiles(folder); !s) return s;
    return checkProjectComparison();
}
} // namespace Editor::Vcs
