#include "RepositoryChecks.hpp"
#include <cstdlib>
#include <fstream>
#include <iostream>

namespace {
using namespace Editor::Vcs;
using Files = std::vector<Change>;
namespace fs = std::filesystem;

void check(bool ok, int line, const std::string& error = {}) {
    if (ok) return;
    std::cerr << "Perforce fixture failed at line " << line << "  " << error << '\n';
    std::exit(1);
}
template<class T> T require(Result<T> result, int line) {
    if (!result) check(false, line, result.error());
    return std::move(*result);
}
#define CHECK(expr) check(bool(expr), __LINE__, #expr)
#define GET(expr) require((expr), __LINE__)

std::string read(const std::string& path) {
    std::ifstream in(path);
    return {std::istreambuf_iterator<char>(in), {}};
}
} // namespace

int main() {
    const auto root = fs::current_path();
    const auto home = root.parent_path().string();
    CHECK(home.starts_with("/tmp/alpha-p4-test.") && root.filename() == "ws");
    CHECK(std::getenv("P4PORT") && std::getenv("P4PORT") == "rsh:" + home + "/p4d -r " + home + "/db -L " + home +
                                                             "/log -i");
    CHECK(checkRepository());
    Repository repo(root, Provider::Perforce);
    auto files = [&](std::initializer_list<std::string> paths) {
        const auto status = GET(repo.status());
        Files result;
        for (auto& path : paths) {
            auto it = std::ranges::find(status.changes, path, &Change::path);
            CHECK(it != status.changes.end());
            result.push_back(*it);
        }
        return result;
    };
    auto target = GET(repo.inspect("233"));
    auto mixed = files({".gitignore", "default add", "new", "editMe", "deleteMe", "alternate"});
    auto stale = target;
    stale.description += " changed";
    CHECK(!repo.moveTo(stale, mixed));
    CHECK(!files({"new"}).front().staged);
    auto moved = GET(repo.moveTo(target, mixed));
    CHECK(moved.paths.size() == mixed.size() && GET(repo.inspect("234")).paths.empty());
    CHECK(!repo.moveTo(target, mixed));
    CHECK(GET(repo.moveTo(moved, files({"new", ".gitignore"}))) == moved);
    const Changelist defaults{.id = "default"};
    CHECK(repo.moveTo(defaults, files({"new", "alternate"})));
    CHECK(files({"new"}).front().changelist == "default");
    auto ignored = GET(repo.ignoredAdds(GET(repo.status()).changes));
    CHECK(ignored.size() == 501 && repo.unopen(ignored));
    for (auto& file : ignored) CHECK(file.ignored && read(file.path) == "generated\n");
    CHECK(GET(repo.ignoredAdds(GET(repo.status()).changes)).empty());

    CHECK(repo.unopen(files({"deleteMe", "editMe"})));
    CHECK(!fs::exists("deleteMe") && read("editMe") == "changed\n");
    CHECK(repo.moveTo(defaults, files({"deleteMe", "editMe"})));
    auto revert = files({"editMe", "deleteMe", "new"});
    auto outdated = revert;
    outdated.front().stamp += "old";
    CHECK(!repo.revert(outdated));
    CHECK(!fs::exists("deleteMe") && read("editMe") == "changed\n");
    CHECK(repo.revert(revert));
    CHECK(read("editMe") == "base editMe\n" && read("deleteMe") == "base deleteMe\n" && read("new") == "new\n");

    CHECK(repo.checkout(Files{{"locked"}}, Checkout::LockSubmit));
    CHECK(repo.checkout(Files{{"existing"}}, Checkout::ExclusiveType));
    CHECK(repo.checkout(files({"existing"}), Checkout::ExclusiveType));
    CHECK(repo.checkout(files({"existing"}), Checkout::UnlockSubmit));
    CHECK(!files({"existing"}).front().locked && files({"existing"}).front().exclusive);
    CHECK(repo.checkout(Files{{"shared"}}, Checkout::Edit));
    auto primary = files({"shared"});
    CHECK(setenv("P4CLIENT", "same-root", 1) == 0);
    CHECK(!repo.unopen(primary));
    CHECK(setenv("P4CLIENT", "secondary", 1) == 0 && setenv("P4USER", "bob", 1) == 0);
    const std::vector<std::string> save{"shared", "locked", "existing", "free", "missing", "new-file", "stale"};
    const auto wrongClient = GET(repo.editAccess(save));
    CHECK(wrongClient[0].state == SaveState::Blocked && wrongClient[0].reason == AccessReason::Mapping);
    Repository other(root.parent_path() / "other", Provider::Perforce);
    for (int pass = 0; pass != 2; ++pass) {
        const auto rows = GET(other.editAccess(save));
        CHECK(rows[0].state == SaveState::Blocked && rows[1].state == SaveState::Blocked);
        CHECK(rows[2].state == SaveState::Blocked && rows[2].exclusive);
        CHECK(rows[3].state == SaveState::Blocked && rows[3].exclusive);
        CHECK(rows[4].state == SaveState::Blocked && rows[5].state == SaveState::Untracked);
        CHECK(rows[0].reason == AccessReason::Checkout && rows[3].reason == AccessReason::Checkout);
        CHECK(rows[1].reason == AccessReason::Locked && rows[2].reason == AccessReason::Locked);
        CHECK(rows[4].reason == AccessReason::Outdated && rows[6].reason == AccessReason::Outdated);
    }
    CHECK(GET(other.status()).changes.empty());
    CHECK(!other.checkout(Files{{"shared"}, {"existing"}}, Checkout::Edit));
    CHECK(!other.checkout(Files{{"locked"}}, Checkout::Edit));
    CHECK(!other.checkout(Files{{"stale"}}, Checkout::Edit));
    CHECK(!other.checkout(Files{{"missing"}}, Checkout::Edit));
    CHECK(!other.apply(Action::Edit, "stale"));
    CHECK(!other.apply(Action::Edit, "locked"));
    CHECK(!other.checkout(Files{{"shared"}, {"locked"}}, Checkout::LockSubmit));
    CHECK(GET(other.status()).changes.empty());
    CHECK(other.checkout(Files{{"shared"}, {"free"}}, Checkout::Edit));
    const auto opened = GET(other.editAccess(save));
    CHECK(opened[0].state == SaveState::Open && opened[3].state == SaveState::Open && opened[3].exclusive);
    CHECK(setenv("P4PORT", "rsh:/usr/bin/false", 1) == 0);
    CHECK(GET(other.editAccess(save))[0].state == SaveState::Offline);
    CHECK(!other.checkout(Files{{"missing"}}, Checkout::Edit));
    std::cout << "Perforce pending files and checkout checks passed\n";
}
