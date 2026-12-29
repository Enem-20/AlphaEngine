#pragma once
#include "RepositorySettings.hpp"
#include "LocalArchive.hpp"
#include <chrono>

namespace Editor::Vcs {
// No installed VCS tools, personal settings, or network needed.
inline Status checkRepositorySetup() {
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
    for (const char* invalid : {"//depot/... //client/...", "//depot/../...", "//depot/*", "//depot///..."}) {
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
