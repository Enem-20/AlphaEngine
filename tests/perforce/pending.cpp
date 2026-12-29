#include "RepositoryChecks.hpp"
#include "OfflineEdits.hpp"
#include "DraftSync.hpp"
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <thread>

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
bool waitFor(auto condition) {
    using namespace std::chrono_literals;
    const auto end = std::chrono::steady_clock::now() + 8s;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= end) return false;
        std::this_thread::sleep_for(5ms);
    }
    return true;
}
void checkDrafts(Repository& repo, const fs::path& root) {
    const auto cache = root.parent_path() / "cache";
    const std::vector<std::string> files{"draftOK", "draftExclusive", "draftLost", "draftSilent", "draftVerify",
                                         "draftRace", "draftLock", "draftType", "draftTypeRace"};
    auto original = [](const auto& file) { return "base " + file + "\n"; };
    auto draft = [](const auto& file) { return "private " + file + "\n"; };
    CHECK(OfflineEdits::set(root, true, cache));
    for (const auto& file : files) {
        CHECK(OfflineEdits::access(root / file).localSave);
        CHECK(OfflineEdits::write(root / file, original(file), draft(file)));
        CHECK(OfflineEdits::drafted(root / file) && read(file) == original(file));
    }
    OfflineEdits::release();
    CHECK(OfflineEdits::enabled(root, cache));
    // Pause only this fixture's pipe transport, keeping the same client,
    // connection string and saved drafts throughout the outage.
    const auto server = root.parent_path() / "p4d", paused = root.parent_path() / "paused";
    CHECK(fs::is_symlink(server) && !fs::exists(paused));
    fs::rename(server, paused);
    CHECK(!repo.checkout(Files{{"draftOK"}}, Checkout::Edit));
    CHECK(OfflineEdits::read(root / "draftOK") == "private draftOK\n" && read("draftOK") == "base draftOK\n");
    fs::rename(paused, server);
    for (const auto& file : files) {
        CHECK(OfflineEdits::read(root / file) == draft(file));
        const auto mode = file.starts_with("draftType") ? Checkout::ExclusiveType : Checkout::Edit;
        const auto status = repo.checkout(Files{{file}}, mode);
        CHECK(bool(status) == (file == "draftOK" || file == "draftExclusive" || file == "draftType"));
        if (status) {
            CHECK(OfflineEdits::confirmOpened(root / file));
            CHECK(!OfflineEdits::drafted(root / file) && read(file) == draft(file));
        } else {
            // The server opened these files. Writable permissions alone are
            // insufficient if either the reply or the final check failed.
            CHECK((fs::status(file).permissions() & fs::perms::owner_write) != fs::perms::none);
            CHECK(OfflineEdits::read(root / file) == draft(file));
            CHECK(OfflineEdits::drafted(root / file) && read(file) == original(file));
        }
    }
    {
        fs::rename(server, paused);
        auto worker = OfflineEdits::startAccess(root, DraftSync{root});
        CHECK(waitFor([] { return !OfflineEdits::checkingAccess(); }));
        CHECK(OfflineEdits::takeNotice().contains("offline"));
        CHECK(OfflineEdits::read(root / "draftLost") == "private draftLost\n" && read("draftLost") == "base draftLost\n");
        fs::rename(paused, server);
        // No visible document, manual refresh or additional edit command.
        CHECK(waitFor([&] { return !OfflineEdits::drafted(root / "draftLost"); }));
    }
    const auto fresh = GET(repo.editAccess(files));
    CHECK(fresh.size() == files.size());
    for (const auto& state : fresh) {
        const auto& file = state.path;
        CHECK(state.exclusive == (file == "draftExclusive" || file.starts_with("draftType")));
        if (file == "draftRace" || file == "draftLock" || file == "draftTypeRace") {
            CHECK(state.state == SaveState::Blocked);
            CHECK(state.reason == (file == "draftRace" ? AccessReason::Outdated : AccessReason::Locked));
            CHECK(OfflineEdits::read(root / file) == draft(file) && read(file) == original(file));
        } else {
            CHECK(state.state == SaveState::Open && !state.added);
            CHECK(!OfflineEdits::drafted(root / file) && read(file) == draft(file));
        }
    }
    OfflineEdits::release();
}
void checkDraftSync(Repository& repo, const fs::path& root) {
    const auto home = root.parent_path(), cache = home / "sync-cache";
    const auto server = home / "p4d", paused = home / "paused", lost = home / "lost-ack";
    const std::vector<std::string> files{"autoPlain", "autoExclusive", "autoLocked",
                                         "autoConflict", "autoClean", "autoLost"};
    auto save = [&](const std::string& file) {
        CHECK(OfflineEdits::write(root / file, "base " + file + "\n", "private " + file + "\n"));
    };
    CHECK(OfflineEdits::set(root, true, cache));
    CHECK(fs::is_symlink(server) && !fs::exists(paused));
    fs::rename(server, paused);
    for (auto file : {"autoPlain", "autoExclusive", "autoLocked", "autoConflict"}) save(file);
    OfflineEdits::release();
    fs::permissions("autoConflict", fs::perms::owner_write, fs::perm_options::add);
    std::ofstream("autoConflict") << "external\n";
    fs::permissions("autoConflict", fs::perms::owner_write, fs::perm_options::remove);
    CHECK(OfflineEdits::enabled(root, cache));
    {
        auto worker = OfflineEdits::startAccess(root, DraftSync{root});
        CHECK(waitFor([] { return !OfflineEdits::checkingAccess(); }));
        CHECK(OfflineEdits::takeNotice().contains("offline"));
        CHECK(OfflineEdits::draftCount() == 4 && read("autoPlain") == "base autoPlain\n");
        fs::rename(paused, server);
        // Closed drafts must resume without a preview or user refresh.
        CHECK(waitFor([] { return OfflineEdits::draftCount() == 2; }));
        CHECK(read("autoPlain") == "private autoPlain\n" && read("autoExclusive") == "private autoExclusive\n");
        OfflineEdits::preview(root / "autoClean");
        CHECK(waitFor([] { return !OfflineEdits::checkingAccess(); }));
        CHECK(OfflineEdits::access(root / "autoClean").reason == AccessReason::Checkout);
        // The wrapper drops the edit reply and cuts the transport. Keep
        // the bytes private until a later probe confirms the server state.
        save("autoLost");
        CHECK(waitFor([&] { return fs::is_symlink(lost) && !OfflineEdits::checkingAccess(); }));
        CHECK(OfflineEdits::drafted(root / "autoLost") && read("autoLost") == "base autoLost\n");
        CHECK(OfflineEdits::read(root / "autoLost") == "private autoLost\n");
        fs::rename(lost, server);
        CHECK(waitFor([&] { return !OfflineEdits::drafted(root / "autoLost"); }));
    }
    const auto result = GET(repo.editAccess(files));
    const auto status = GET(repo.status());
    CHECK(result.size() == files.size());
    for (const auto& entry : result) {
        const auto& file = entry.path;
        auto open = std::ranges::find(status.changes, file, &Change::path);
        CHECK(entry.exclusive == (file == "autoExclusive"));
        if (file == "autoClean" || file == "autoConflict" || file == "autoLocked") {
            CHECK(entry.state == SaveState::Blocked);
            CHECK(open == status.changes.end() || !open->staged);
            CHECK(entry.reason == (file == "autoLocked" ? AccessReason::Locked : AccessReason::Checkout));
            CHECK(read(file) == (file == "autoConflict" ? "external\n" : "base " + file + "\n"));
            CHECK(OfflineEdits::drafted(root / file) == (file != "autoClean"));
            if (file != "autoClean") CHECK(OfflineEdits::read(root / file) == "private " + file + "\n");
        } else {
            CHECK(entry.state == SaveState::Open && !entry.added);
            CHECK(open != status.changes.end() && open->staged && open->status == "edit");
            CHECK(!open->locked && open->changelist == "default" && open->exclusive == entry.exclusive);
            CHECK(!OfflineEdits::drafted(root / file) && read(file) == "private " + file + "\n");
        }
    }
    OfflineEdits::release();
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
    CHECK(other.checkout(Files{{"autoLocked"}}, Checkout::LockSubmit));
    CHECK(setenv("P4CLIENT", "primary", 1) == 0 && setenv("P4USER", "alice", 1) == 0);
    checkDrafts(repo, root);
    checkDraftSync(repo, root);
    CHECK(setenv("P4CLIENT", "secondary", 1) == 0 && setenv("P4USER", "bob", 1) == 0);
    CHECK(setenv("P4PORT", "rsh:/usr/bin/false", 1) == 0);
    CHECK(GET(other.editAccess(save))[0].state == SaveState::Offline);
    CHECK(!other.checkout(Files{{"missing"}}, Checkout::Edit));
    std::cout << "Perforce pending files, checkout and draft checks passed\n";
}
