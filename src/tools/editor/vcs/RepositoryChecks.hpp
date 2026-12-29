#pragma once
#include "Repository.hpp"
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
// Run without opening the user's repository or making any server requests.
inline Status checkRepository() {
    std::stop_source source;
    source.request_stop();
    Repository cancelled({}, Provider::Auto, source.get_token());
    if (cancelled.verifyWorkspace() || cancelled.status() || cancelled.read("file", "head") ||
        cancelled.history("file") || cancelled.projectHistory() || cancelled.changes("@1", "@2") ||
        cancelled.compare({}, "@1", "@2") || cancelled.apply(Action::Stage, "file") || cancelled.inspect("1") ||
        cancelled.create("Scoped", {}) || cancelled.publish(Publish::Submit, {}))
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
    return checkProjectComparison();
}
} // namespace Editor::Vcs
