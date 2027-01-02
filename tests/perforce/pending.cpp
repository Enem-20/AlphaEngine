#include "RepositoryChecks.hpp"
#include "OfflineEdits.hpp"
#include "DraftSync.hpp"
#include <Alpha/Contracts/IO.hpp>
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
void require(Status result, int line) {
    if (!result) check(false, line, result.error());
}
#define CHECK(expr) check(bool(expr), __LINE__, #expr)
#define GET(expr) require((expr), __LINE__)

std::string read(const fs::path& path) {
    std::ifstream in(path);
    return {std::istreambuf_iterator<char>(in), {}};
}
const SyncFile& incoming(const SyncPlan& plan, const std::string& path) {
    auto file = std::ranges::find(plan.files, path, &SyncFile::path);
    check(file != plan.files.end(), __LINE__, "Missing incoming file " + path);
    return *file;
}
void checkInitialSync(const fs::path& home) {
    const auto root = home / "fresh";
    Repository repo(root, Provider::Perforce);
    const auto plan = GET(repo.previewSync());
    CHECK(plan.client == "fresh" && plan.stream == "//Game/_Main");
    CHECK(!plan.change.empty() && plan.files.size() == 283 && !plan.blocked());
    CHECK(incoming(plan, "assets/level @#1").action == "add");
    CHECK(incoming(plan, "story").revision == "2");
    CHECK(!fs::exists(root / "assets") && !fs::exists(root / "story"));
    Repository git(root, Provider::Git);
    CHECK(!git.previewSync() && !git.sync(plan));
    std::stop_source cancelled;
    cancelled.request_stop();
    Repository stopped(root, Provider::Perforce, cancelled.get_token());
    CHECK(!stopped.previewSync() && !stopped.sync(plan));

    // A missing connection or different client after review must not start a transfer.
    fs::rename(home / "p4d", home / "paused");
    CHECK(!repo.previewSync() && !repo.sync(plan));
    fs::rename(home / "paused", home / "p4d");
    std::ofstream(root / ".p4fixture") << "P4CLIENT=writer\n";
    CHECK(!repo.sync(plan));
    std::ofstream(root / ".p4fixture") << "P4CLIENT=fresh\n";
    CHECK(!fs::exists(root / "story"));

    // The project can be a subtree of the workspace.
    fs::create_directory(root / "assets");
    Repository assets(root / "assets", Provider::Perforce);
    const auto scoped = GET(assets.previewSync());
    CHECK(!scoped.blocked() && scoped.files.size() == 281);
    CHECK(incoming(scoped, "level @#1").action == "add");
    CHECK(!assets.sync(plan));
    fs::remove(root / "assets");
    fs::create_directory(home / "outside");
    fs::create_directory_symlink(home / "outside", root / "assets");
    CHECK(!repo.sync(plan) && fs::is_empty(home / "outside"));
    fs::remove(root / "assets");

    // A new local file appeared after preview. Refuse the entire batch even
    // if the file is read-only and Perforce would normally overwrite it.
    std::ofstream(root / "story") << "local\n";
    fs::permissions(root / "story", fs::perms::owner_read);
    CHECK(!repo.sync(plan));
    const auto conflict = GET(repo.previewSync());
    CHECK(conflict.blocked() && !incoming(conflict, "story").conflict.empty());
    CHECK(!repo.sync(conflict));
    CHECK(read(root / "story") == "local\n" && !fs::exists(root / "assets"));
    fs::remove(root / "story");
    GET(repo.sync(GET(repo.previewSync())));
    CHECK(GET(repo.previewSync()).files.empty());
    CHECK(read(root / "story") == "next\n" && !fs::exists(root / "obsolete"));
    CHECK(read(root / "assets/level @#1") == "new\n");
    CHECK(read(root / "texture") == std::string("binary\0data", 11));
    for (int i = 1; i <= 280; ++i)
        CHECK(read(root / "assets" / ("asset " + std::to_string(i))) == std::to_string(i) + "\n");
}
void checkIncrementalSync(const fs::path& home) {
    const auto root = home / "reader";
    Repository repo(root, Provider::Perforce);
    // p4 sync -n can report a checked-out file as an informational message.
    // Never silently omit that conflict and apply the rest of the list.
    const auto opened = GET(repo.previewSync());
    CHECK(opened.blocked() && !incoming(opened, "story").conflict.empty() && !repo.sync(opened));
    auto changes = GET(repo.status()).changes;
    auto edit = std::ranges::find(changes, std::string("story"), &Change::path);
    CHECK(edit != changes.end() && edit->staged);
    GET(repo.revert(Files{*edit}));
    const auto plan = GET(repo.previewSync());
    CHECK(!plan.blocked() && plan.files.size() == 3);
    CHECK(incoming(plan, "story").action == "update" && incoming(plan, "story").revision == "2");
    CHECK(incoming(plan, "obsolete").action == "delete");
    CHECK(incoming(plan, "assets/level @#1").action == "add");
    CHECK(read(root / "story") == "base\n" && read(root / "obsolete") == "old\n");
    CHECK(!fs::exists(root / "assets/level @#1"));
    GET(repo.checkout(Files{{"assets/asset 1"}}, Checkout::Edit));
    std::ofstream(root / "assets/asset 1") << "local work\n";

    // Preserve local deletion and a local edit of a file the server deleted,
    // even when the original size, timestamp and read-only mode still match.
    fs::rename(root / "story", home / "removed-story");
    const auto stamp = fs::last_write_time(root / "obsolete");
    fs::permissions(root / "obsolete", fs::perms::owner_write, fs::perm_options::add);
    std::ofstream(root / "obsolete") << "own\n";
    fs::permissions(root / "obsolete", fs::perms::owner_write, fs::perm_options::remove);
    fs::last_write_time(root / "obsolete", stamp);
    CHECK(!repo.sync(plan));
    const auto conflict = GET(repo.previewSync());
    CHECK(conflict.blocked() && !incoming(conflict, "story").conflict.empty());
    CHECK(!incoming(conflict, "obsolete").conflict.empty() && !repo.sync(conflict));
    CHECK(!fs::exists(root / "story") && read(root / "obsolete") == "own\n");
    CHECK(!fs::exists(root / "assets/level @#1"));
    fs::rename(home / "removed-story", root / "story");
    fs::permissions(root / "obsolete", fs::perms::owner_write, fs::perm_options::add);
    std::ofstream(root / "obsolete") << "old\n";
    fs::permissions(root / "obsolete", fs::perms::owner_write, fs::perm_options::remove);

    // Simulate another submit between review and confirmation.
    const auto reviewed = GET(repo.previewSync());
    CHECK(!reviewed.blocked());
    Repository writer(home / "writer", Provider::Perforce);
    GET(writer.checkout(Files{{"story"}}, Checkout::Edit));
    std::ofstream(home / "writer/story") << "latest\n";
    auto advance = GET(writer.create("Advance during review", std::vector<std::string>{"story"}));
    const auto submitted = GET(writer.publish(Publish::Submit, advance));
    CHECK(submitted.submitted && !repo.sync(reviewed));
    CHECK(read(root / "story") == "base\n" && read(root / "obsolete") == "old\n");
    const auto latest = GET(repo.previewSync());
    CHECK(latest.change == submitted.id && incoming(latest, "story").revision == "3");
    std::ofstream(home / "interrupt-sync") << "stop\n";
    CHECK(!repo.sync(latest) && fs::exists(home / "interrupted"));
    CHECK(!repo.sync(latest));
    const auto remaining = GET(repo.previewSync());
    CHECK(remaining.files.size() == 2 && !remaining.blocked() && remaining.change == latest.change);
    GET(repo.sync(remaining));
    CHECK(GET(repo.previewSync()).files.empty());
    CHECK(read(root / "story") == "latest\n" && !fs::exists(root / "obsolete"));
    CHECK(read(root / "assets/level @#1") == "new\n");
    CHECK(read(root / "assets/asset 1") == "local work\n");
}
void checkReviewSync(const fs::path& home) {
    const auto root = home / "reader", other = home / "writer";
    Repository reader(root, Provider::Perforce), writer(other, Provider::Perforce);
    const std::string edit = "assets/asset 2", added = "assets/review addition";
    const std::string external = "assets/asset 3", ordinary = "assets/asset 4";
    const auto stamp = fs::last_write_time(root / edit) - std::chrono::hours(24);

    // A review is submitted in a different workspace. Both original opens
    // and the shelf remain in the author's numbered changelist.
    GET(reader.checkout(Files{{edit}}, Checkout::Edit));
    Alpha::IO::OutputFile(root / edit) << "review\n";
    Alpha::IO::OutputFile(root / added) << "addition\n";
    GET(reader.apply(Action::Add, added));
    fs::permissions(root / external, fs::perms::owner_write, fs::perm_options::add);
    Alpha::IO::OutputFile(root / external) << "external\n";
    fs::permissions(root / external, fs::perms::owner_write, fs::perm_options::remove);
    for (const auto& path : {edit, added, external}) fs::last_write_time(root / path, stamp);
    const auto pending = GET(reader.create("Review", std::vector<std::string>{edit, added}));
    const auto review = GET(reader.publish(Publish::Shelve, pending));
    CHECK(review.shelved && review.shelf.size() == 2 && review.paths.size() == 2);

    GET(writer.checkout(Files{{edit}, {external}, {ordinary}}, Checkout::Edit));
    for (const auto& path : {edit, added, external}) Alpha::IO::OutputFile(other / path) << read(root / path);
    Alpha::IO::OutputFile(other / ordinary) << "incoming\n";
    GET(writer.apply(Action::Reconcile, added, "add"));
    const std::vector<std::string> paths{edit, added, external, ordinary};
    const auto submit = GET(writer.create("Submit reviewed changes", paths));
    CHECK(GET(writer.publish(Publish::Submit, submit)).submitted);
    // The preview notice for a local add still names #1 after a second
    // submission. Only the actual incoming #2 is authoritative.
    GET(writer.checkout(Files{{added}}, Checkout::Edit));
    Alpha::IO::OutputFile(other / added) << "second version\n";
    Alpha::IO::OutputFile(root / added) << "second version\n";
    fs::last_write_time(root / added, stamp);
    const auto second = GET(writer.create("Second version", std::vector<std::string>{added}));
    const auto submitted = GET(writer.publish(Publish::Submit, second));
    GET(writer.checkout(Files{{edit}}, Checkout::Edit));
    Alpha::IO::OutputFile(other / edit) << "next change\n";

    const auto before = GET(reader.inspect(review.id));
    const auto plan = GET(reader.previewSync());
    CHECK(plan.change == submitted.id && plan.files.size() == 4 && !plan.blocked());
    CHECK(incoming(plan, added).revision == "2" && incoming(plan, added).have.empty());
    for (const auto& path : {edit, added}) {
        const auto& file = incoming(plan, path);
        CHECK(file.metadataOnly() && file.openedChange == review.id);
    }
    CHECK(incoming(plan, external).metadataOnly() && incoming(plan, external).openedChange.empty());
    CHECK(!incoming(plan, ordinary).metadataOnly() && incoming(plan, ordinary).openedChange.empty());
    auto checkCopies = [&] {
        CHECK(read(root / edit) == "review\n" && read(root / added) == "second version\n");
        CHECK(read(root / external) == "external\n");
        for (const auto& path : {edit, added, external}) CHECK(fs::last_write_time(root / path) == stamp);
    };
    checkCopies();
    CHECK(GET(reader.previewSync()) == plan && GET(reader.inspect(review.id)) == before);
    CHECK(read(root / ordinary) == "4\n" && GET(reader.read(external, "have")) == "3\n");

    // Same size and timestamp, different bytes. No part of the mixed plan
    // may be applied, including the ordinary incoming file.
    Alpha::IO::OutputFile(root / edit) << "edited\n";
    fs::last_write_time(root / edit, stamp);
    CHECK(!reader.sync(plan));
    const auto conflict = GET(reader.previewSync());
    CHECK(conflict.blocked() && !incoming(conflict, edit).conflict.empty() && conflict.files.size() == 4);
    CHECK(read(root / edit) == "edited\n" && read(root / ordinary) == "4\n");
    Alpha::IO::OutputFile(root / edit) << "review\n";
    fs::last_write_time(root / edit, stamp);
    CHECK(GET(reader.inspect(review.id)) == before && GET(reader.previewSync()) == plan);
    checkCopies();

    GET(reader.sync(plan));
    CHECK(GET(reader.previewSync()).files.empty());
    const auto retained = GET(reader.inspect(review.id));
    CHECK(retained.shelved && retained.paths.empty() && retained.shelf == review.shelf);
    for (const auto& path : {edit, added})
        CHECK((fs::status(root / path).permissions() & fs::perms::owner_write) == fs::perms::none);
    checkCopies();
    CHECK(read(root / ordinary) == "incoming\n");
    for (const auto& path : paths) CHECK(GET(reader.read(path, "have")) == read(root / path));
    auto checkOpen = [](Repository& repo, const std::string& path) {
        const auto status = GET(repo.status());
        auto row = std::ranges::find(status.changes, path, &Change::path);
        CHECK(row != status.changes.end() && row->staged && row->status == "edit" && row->changelist == "default");
    };
    checkOpen(reader, "assets/asset 1");
    checkOpen(writer, edit);
    CHECK(read(root / "assets/asset 1") == "local work\n" && read(other / edit) == "next change\n");
}
void checkAddedMatches(const fs::path& home) {
    const auto root = home / "reader", other = home / "writer";
    Repository reader(root, Provider::Perforce), writer(other, Provider::Perforce);
    const std::string empty = "assets/empty", asset = "assets/data.bin";
    std::string data(8 * 1024 * 1024, '\0');
    data += "\xff\xfe";
    const std::vector<std::string> paths{empty, asset};
    for (const auto& dir : {root, other}) {
        Alpha::IO::OutputFile(dir / empty).close();
        Alpha::IO::OutputFile(dir / asset, Alpha::IO::binary) << data;
        cli::Commands client{dir, {}};
        GET(client.p4({"add", "-t", "binary", empty, asset}));
    }
    const auto first = GET(reader.create("Empty", std::vector<std::string>{empty}));
    const auto second = GET(reader.create("Binary", std::vector<std::string>{asset}));
    const auto one = GET(reader.publish(Publish::Shelve, first));
    const auto two = GET(reader.publish(Publish::Shelve, second));
    const auto submit = GET(writer.create("Reviewed assets", paths));
    CHECK(GET(writer.publish(Publish::Submit, submit)).submitted);
    const auto plan = GET(reader.previewSync());
    CHECK(!plan.blocked() && plan.files.size() == 2);
    CHECK(incoming(plan, empty).openedChange == one.id && incoming(plan, asset).openedChange == two.id);
    fs::resize_file(root / asset, data.size() - 1);
    CHECK(!reader.sync(plan) && GET(reader.previewSync()).blocked());
    CHECK(fs::file_size(root / asset) == data.size() - 1 && GET(reader.inspect(one.id)).paths == one.paths);
    Alpha::IO::OutputFile(root / asset, Alpha::IO::binary) << data;
    GET(reader.sync(plan));
    CHECK(GET(reader.previewSync()).files.empty());
    CHECK(GET(reader.inspect(one.id)).shelf == one.shelf && GET(reader.inspect(two.id)).shelf == two.shelf);
    CHECK(fs::file_size(root / empty) == 0 && read(root / asset) == data);
}
void checkUnrelatedOpens(const fs::path& home) {
    const auto root = home / "reader", other = home / "writer";
    Repository reader(root, Provider::Perforce), writer(other, Provider::Perforce);
    const std::vector<std::string> paths{"assets/asset 5", "assets/asset 6", "assets/asset 7", "assets/asset 8"};
    for (const auto& path : paths) {
        GET(reader.checkout(Files{{path}}, Checkout::Edit));
        GET(writer.checkout(Files{{path}}, Checkout::Edit));
        for (const auto& dir : {root, other}) Alpha::IO::OutputFile(dir / path) << "same\n";
    }
    const auto unshelved = GET(reader.create("In progress", std::vector<std::string>{paths[1]}));
    const auto review = GET(reader.create("Locked", std::vector<std::string>{paths[2]}));
    const auto shelf = GET(reader.publish(Publish::Shelve, review));
    const auto submit = GET(writer.create("Coincident update", paths));
    CHECK(GET(writer.publish(Publish::Submit, submit)).submitted);
    const auto newer = GET(reader.create("Later work", std::vector<std::string>{paths[3]}));
    const auto later = GET(reader.publish(Publish::Shelve, newer));
    cli::Commands client{root, {}};
    GET(client.p4({"lock", "-c", shelf.id, paths[2]}));
    const auto blocked = GET(reader.previewSync());
    CHECK(blocked.blocked() && !reader.sync(blocked));
    for (const auto& path : paths) CHECK(!incoming(blocked, path).conflict.empty() && read(root / path) == "same\n");
    CHECK(GET(reader.inspect(unshelved.id)).paths == unshelved.paths);
    CHECK(GET(reader.inspect(shelf.id)).shelf == shelf.shelf);
    CHECK(GET(reader.inspect(later.id)) == later);
    const auto after = GET(reader.status());
    auto locked = std::ranges::find(after.changes, paths[2], &Change::path);
    CHECK(locked != after.changes.end() && locked->locked);
}
void checkReviewDescription(const Changelist& change, const std::string& original) {
    CHECK(change.shelved && !change.submitted && change.description.contains(original));
    auto tag = change.description.find("#review");
    CHECK(tag != std::string::npos && tag == change.description.rfind("#review"));
}
void checkShelfReview(Repository& repo, const Changelist& source) {
    CHECK(source.shelved && !source.shelf.empty() && source.reviewChange.empty());
    const auto before = GET(repo.status()).branches.size();
    const auto copy = GET(repo.publish(Publish::Review, source));
    checkReviewDescription(copy, source.description);
    CHECK(copy.id != source.id && copy.restricted == source.restricted && copy.paths.empty());
    CHECK(copy.shelf == source.shelf && std::ranges::all_of(copy.shelf, [](const auto& file) {
        return !file.digest.empty();
    }));
    const auto linked = GET(repo.inspect(source.id));
    auto expected = source;
    expected.reviewChange = copy.id;
    CHECK(linked == expected);
    const auto after = GET(repo.status()).branches;
    CHECK(after.size() == before + 1);

    // Neither a stale preview nor either side of the new link can create
    // another request. Check the server through a fresh inspection too.
    CHECK(!repo.publish(Publish::Review, source));
    CHECK(!repo.publish(Publish::Review, linked));
    CHECK(!repo.publish(Publish::Review, copy));
    CHECK(GET(repo.status()).branches == after);
    CHECK(GET(repo.inspect(copy.id)) == copy && GET(repo.inspect(source.id)) == linked);
}
void checkReviewPublication(const fs::path& home) {
    const auto root = home / "writer";
    Repository repo(root, Provider::Perforce);
    cli::Commands client{root, {}};
    GET(client.p4({"property", "-a", "-n", "P4.Swarm.URL", "-v", "https://example.test/swarm/"}));
    const auto latest = GET(repo.previewSync()).change;
    const std::string edit = "assets/asset 9", added = "assets/new library asset";
    const std::string saved = "assets/asset 10", extra = "assets/extra asset";
    GET(repo.checkout(Files{{edit}, {saved}}, Checkout::Edit));
    Alpha::IO::OutputFile(root / edit) << "before\n";
    Alpha::IO::OutputFile(root / saved) << "saved\n";
    for (const auto& path : {added, extra}) {
        Alpha::IO::OutputFile(root / path) << "add " << path << "\n";
        GET(repo.apply(Action::Add, path));
    }
    const auto existing = GET(repo.create("Saved version", std::vector<std::string>{saved, extra}));
    const auto shelf = GET(repo.publish(Publish::Shelve, existing));
    const auto pending = GET(repo.create("Update assets\nKeep this line", std::vector<std::string>{edit, added}));
    const auto before = GET(repo.status()).branches;

    // A same-size edit with its old mtime must invalidate the preview before
    // even the description changes or a new shelf is created.
    const auto stamp = fs::last_write_time(root / edit);
    Alpha::IO::OutputFile(root / edit) << "edited\n";
    fs::last_write_time(root / edit, stamp);
    CHECK(!repo.publish(Publish::Review, pending));
    const auto stale = GET(repo.inspect(pending.id));
    CHECK(!stale.shelved && !stale.submitted && stale.description == pending.description);
    CHECK(stale.paths == pending.paths && stale.reviewChange.empty() && read(root / edit) == "edited\n");
    CHECK(GET(repo.status()).branches == before);
    Alpha::IO::OutputFile(root / edit) << "before\n";
    fs::last_write_time(root / edit, stamp);
    const auto reviewed = GET(repo.publish(Publish::Review, pending));
    checkReviewDescription(reviewed, pending.description);
    CHECK(reviewed.swarmUrl == "https://example.test/swarm/changes/" + pending.id);
    CHECK(reviewed.id == pending.id && reviewed.paths == pending.paths && reviewed.actions == pending.actions);
    CHECK(reviewed.shelf.size() == 2 && GET(repo.inspect(shelf.id)) == shelf);
    for (std::size_t i = 0; i < pending.paths.size(); ++i)
        CHECK(std::ranges::any_of(reviewed.shelf, [&](const auto& file) {
            return file.depot == "//Game/_Main/" + pending.paths[i] && file.action == pending.actions[i];
        }));
    CHECK(!repo.publish(Publish::Review, pending) && !repo.publish(Publish::Review, reviewed));
    CHECK(GET(repo.status()).branches.size() == before.size());

    // A review of an existing shelf must use the stored revisions, even
    // when both the edit and the add have since changed on disk.
    Alpha::IO::OutputFile(root / saved) << "new local edit\n";
    Alpha::IO::OutputFile(root / extra) << "new local addition\n";
    const auto current = GET(repo.inspect(shelf.id));
    CHECK(current.shelf == shelf.shelf && current.paths == shelf.paths);
    checkShelfReview(repo, current);
    CHECK(read(root / saved) == "new local edit\n" && read(root / extra) == "new local addition\n");
    CHECK(GET(repo.inspect(reviewed.id)) == reviewed && GET(repo.previewSync()).change == latest);
    CHECK(GET(repo.read(edit, "head")) == "9\n" && GET(repo.read(saved, "head")) == "10\n");

    // Model Swarm's asynchronous rewrite on the isolated server. Refresh
    // must resolve the review URL without replaying the publication.
    const cli::Args options{"-d", cli::utf8(root)};
    auto form = GET(client.run("p4", options, {"change", "-o", reviewed.id}));
    const auto marker = form.find("\t#review");
    CHECK(marker != form.npos);
    form.insert(marker + 8, "-991");
    GET(client.run("p4", options, {"change", "-i"}, false, form));
    const auto confirmed = GET(repo.inspect(reviewed.id));
    CHECK(confirmed.swarmUrl == "https://example.test/swarm/reviews/991");
    CHECK(confirmed.shelf == reviewed.shelf && !repo.publish(Publish::Review, confirmed));
    CHECK(GET(repo.previewSync()).change == latest);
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
    checkInitialSync(home);
    checkIncrementalSync(home);
    checkReviewSync(home);
    checkAddedMatches(home);
    checkUnrelatedOpens(home);
    std::cout << "Perforce stream Get Latest and conflict checks passed\n";
    checkReviewPublication(home);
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
    const auto shelf = GET(repo.inspect("235"));
    CHECK(shelf.shelved && shelf.paths.empty() && shelf.shelf.size() == 1);
    CHECK(shelf.shelf.front().depot == "//depot/shelfOnly" && shelf.shelf.front().action == "add");
    CHECK(!repo.publish(Publish::Submit, shelf) && GET(repo.inspect("235")) == shelf);
    auto target = GET(repo.inspect("233"));
    const bool local = fs::exists(root / "shelfOnly");
    const auto contents = read(root / "shelfOnly");
    checkShelfReview(repo, shelf);
    CHECK(fs::exists(root / "shelfOnly") == local && read(root / "shelfOnly") == contents);
    CHECK(GET(repo.inspect(target.id)) == target);
    std::cout << "Perforce pending and shelved review checks passed\n";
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
    auto separate = GET(repo.create("Keep shelf while moving working files", std::vector<std::string>{"alternate"}));
    auto shelved = GET(repo.publish(Publish::Shelve, separate));
    CHECK(shelved.shelved && shelved.shelf.size() == 1 && shelved.paths.size() == 1);
    CHECK(!repo.revert(files({"alternate"})) && !repo.moveTo(shelved, files({"new"})));
    CHECK(repo.moveTo(defaults, files({"alternate"})));
    auto preserved = GET(repo.inspect(shelved.id));
    CHECK(preserved.paths.empty() && preserved.shelf == shelved.shelf && preserved.shelved);
    CHECK(files({"alternate"}).front().changelist == "default" && read("alternate") == "alternate\n");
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
