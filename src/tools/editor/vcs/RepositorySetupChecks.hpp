#pragma once
#include "RepositorySettings.hpp"
#include "PerforceDirectory.hpp"
#include "LocalArchive.hpp"
#include <chrono>

namespace Editor::Vcs {
inline Status checkDirectory() {
    using Alpha::Engine::fail;
    using enum DirectoryKind;
    const PerforceConfig saved{"ssl:test:1666", "alice", "old-client"};
    const PerforceConfig form{saved.port, "bob", ""};
    auto user = DirectoryQuery::make(Users, form, saved, "bo");
    auto workspace = DirectoryQuery::make(Workspaces, form, saved, "test");
    constexpr std::string_view view = "//ga/project/...";
    auto prefix = DepotView::prefixAt(view, 4);
    if (prefix != "ga" || DepotView::prefixAt(view, 5) || DepotView::prefixAt(view, view.size()) ||
        DepotView::prefixAt("//depot/...", 2) != "" || DepotView::prefixAt("//garden/...", 4) != "ga" ||
        DepotView(view).complete("Game") != "//Game/project/..." || DepotView("ga").complete("Game") != "//Game/..." ||
        DepotView::prefixAt("////Confe /...", 10) != "Confe" ||
        DepotView("////Confe/project/...").complete("Conference") != "//Conference/project/...")
        return fail("Depot completion lost the name prefix or changed the project path");
    auto depot = DirectoryQuery::make(Depots, form, saved, *prefix);
    if (user.user != "alice" || user.arguments() != cli::Args{"users", "-m", "201", "bo*"} ||
        workspace.arguments() != cli::Args{"clients", "-m", "201", "-u", "bob", "-E", "test*"} ||
        depot.arguments() != cli::Args{"depots"} || depot.prefix != "ga")
        return fail("Perforce completion used unfinished credentials or an unscoped lookup");
    cli::Records rows;
    for (auto raw : {R"({"User":"bob","client":"test-1","name":"Game","type":"local"})",
                     R"({"User":"bob","client":"test-1","name":"game-stream","type":"stream"})",
                     R"({"User":"alice","client":"test../","name":"other","type":"local"})"}) {
        auto record = Alpha::Json::Codec{}.parse(raw);
        if (!record) return fail(record.error());
        rows.push_back(std::move(*record));
    }
    using Options = std::vector<DirectoryPage::Option>;
    const auto depots = DirectoryListing::parse(depot, rows);
    int calls{};
    auto recovered = DirectoryListing::fetch(depot, [&](bool tolerateMissing) -> Result<cli::Records> {
        if (tolerateMissing) return fail("Unexpected suppression of depot warnings");
        return ++calls == 1 ? cli::Records{} : rows;
    });
    if (!recovered || calls != 2 || recovered->page("ga").options.size() != 2 ||
        recovered->page("missing").total != 3 || !recovered->page("missing").options.empty())
        return fail("Empty depot response was treated as a filter miss");
    calls = 0;
    auto empty = DirectoryListing::fetch(depot, [&](bool) -> Result<cli::Records> {
        ++calls;
        return cli::Records{};
    });
    if (empty || calls != 2) return fail("Persistent empty depot list must be retryable");
    calls = 0;
    auto warning = DirectoryListing::fetch(depot, [&](bool) -> Result<cli::Records> {
        ++calls;
        return fail("Server warning");
    });
    if (warning || warning.error() != "Server warning" || calls != 1)
        return fail("Unexpected depot warning suppression or replay");
    if (!DirectoryListing::matches("ЁжИк", "ёжИ") || !depot.validName("Confe(Dev)") ||
        !depot.validName("Art&Game") || !depot.validName("Art..Game") || depot.validName("..") ||
        depot.validName("art/...") || depot.validName("art\nView:"))
        return fail("Perforce name matching or View validation failed");
    if (DirectoryListing::parse(user, rows).page(user.prefix).options != Options{{"bob"}} ||
        DirectoryListing::parse(workspace, rows).page(workspace.prefix).options != Options{{"test-1"}} ||
        depots.page(depot.prefix).options != Options{{"Game"}, {"game-stream", true}})
        return fail("Unexpected Perforce autocomplete option");
    auto changed = DirectoryQuery::make(Depots, form, saved, "game-s");
    if (!depot.sameLookup(changed) || depots.page(changed.prefix).options != Options{{"game-stream", true}} ||
        depots.page("ot").options != Options{{"other"}})
        return fail("Depot typing must filter a single complete listing");
    changed.user = "alice";
    if (depot.sameLookup(changed)) return fail("Reused another user's depot list");
    changed = depot;
    changed.port = "ssl:another:1666";
    if (depot.sameLookup(changed) || workspace.sameLookup(DirectoryQuery::make(Workspaces, form, saved, "new")))
        return fail("Reused a listing for a different server or workspace prefix");
    DirectoryListing many;
    for (unsigned i = 0; i < DirectoryQuery::limit; ++i)
        many.entries.push_back({"depot" + std::to_string(i)});
    many.entries.push_back({"special", true});
    if (!many.page("").more || many.page("spec").options != Options{{"special", true}})
        return fail("Depot results were truncated before filtering");
    const auto timeout = cli::CommandTimeout::forCommand("p4", depot.arguments());
    if (timeout.network <= 6 || timeout.total <= timeout.network ||
        cli::CommandTimeout::forCommand("p4", {"submit"}).total != 120 ||
        cli::CommandTimeout::forCommand("p4", {"info"}).total != 6)
        return fail("Unexpected Perforce directory or background command timeout");
    user.prefix = "-x";
    if (DirectoryListing::read({}, user, {})) return fail("Invalid Perforce directory filter accepted");
    return {};
}

// No installed VCS tools, personal settings, or network needed.
inline Status checkRepositorySetup() {
    if (auto s = checkDirectory(); !s) return s;
    using Alpha::Engine::fail;
    using Alpha::Engine::writeDocumentFile;
    namespace fs = std::filesystem;
    if (!GitSettings::address("git@host:org/game.git") || !GitSettings::address("ssh://git@host:222/project") ||
        !GitSettings::address("https://host/org/project.git") || !GitSettings::address("C:/Repos/My Project") ||
        GitSettings::address("https://token@host/org") || GitSettings::address("ssh://user:password@host/path") ||
        GitSettings::address("ext::command") || GitSettings::address("--upload-pack=command") ||
        GitSettings::address("https://host/path?token=key") || GitSettings::address("git@host:file\nurl"))
        return fail("Unsafe Git origin accepted or valid address rejected");
    WorkspaceSettings ws{{"ssl:host:1666", "local.user", "client-1"}};
    if (!ws.config.validate() || !ws.mapping() || PerforceConfig::endpoint("rsh:command") ||
        PerforceConfig::endpoint("ssl:server:70000") || PerforceConfig::identifier("other\nRoot: /"))
        return fail("Invalid workspace credentials or server address");
    ws.depot = "//игра+art/уровни/...";
    if (!ws.mapping() || PerforceConfig::identifier("игра+art"))
        return fail("Depot View validation must be independent from login validation");
    for (const char* invalid : {"//depot/... //client/...", "//depot/../...", "//depot/*", "//depot///...",
                               "//bad\nView:/...", "//depot/#head/...", "//depot/./..."}) {
        ws.depot = invalid;
        if (ws.mapping()) return fail("Invalid Perforce view accepted");
    }
    std::error_code ec;
    auto temp = fs::temp_directory_path(ec);
    auto root = temp / ("alpha-setup-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (ec || !fs::create_directory(root, ec)) return fail("Cannot create project settings fixture");
    struct Cleanup {
        fs::path root;
        ~Cleanup() {
            std::error_code ec;
            fs::remove_all(root, ec);
        }
    } cleanup{root};
    auto file = root / ".p4config";
    auto read = [&] { return ProjectConfig::read(root, false, ".p4config"); };
    if (!writeDocumentFile(file, "# comment\r\nP4USER=old\r\nP4IGNORE=.p4ignore\r\n"))
        return fail("Cannot prepare Perforce config");
    auto previous = read();
    if (!previous || !previous->save(ws.config) || previous->save(ws.config))
        return fail("Did not protect concurrent changes to P4CONFIG");
    auto current = ProjectConfig::read(root / "sub", true, ".p4config");
    auto bytes = Alpha::Engine::readDocumentFile(file);
    if (!current || current->config.client != ws.config.client || current->config.user != ws.config.user ||
        current->config.port != ws.config.port || !bytes || !bytes->contains("# comment\r\nP4IGNORE=.p4ignore\r\n") ||
        bytes->contains("old"))
        return fail("Lost project configuration on Perforce setup");
    if (ProjectConfig::name() == ".p4config") {
        const auto cache = root / "cache";
        LocalArchive first(root, cache);
        if (!first.store("file", "have", "original") || !first.store(Snapshot{Provider::Perforce, "client-1"}))
            return fail("Cannot prepare workspace cache");
        auto other = ws.config;
        other.client = "other";
        if (!current->save(other)) return fail("Cannot switch test client");
        LocalArchive second(root, cache);
        if (first.folder() != second.folder() || first.revisions() == second.revisions() ||
            second.load("file", "have") || second.snapshot() || !writeDocumentFile(file, *bytes) ||
            LocalArchive(root, cache).load("file", "have").value_or("") != "original")
            return fail("Revision cache crossed workspace boundaries");
    }
    if (!writeDocumentFile(file, "P4PORT=rsh:invalid\n") || read() ||
        !writeDocumentFile(file, "P4PASSWD=test\nP4USER=test\n"))
        return fail("Unsafe P4CONFIG accepted");
    auto secret = read();
    if (!secret || secret->save(ws.config)) return fail("Rewrote a config containing credentials");
    return {};
}
} // namespace Editor::Vcs
