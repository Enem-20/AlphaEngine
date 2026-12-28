#pragma once
#include "Repository.hpp"

namespace Editor::Vcs {
// Run without opening the user's repository or making any server requests.
inline Status checkRepository() {
    std::stop_source source;
    source.request_stop();
    Repository cancelled({}, Provider::Auto, source.get_token());
    if (cancelled.verifyWorkspace() || cancelled.status() || cancelled.read("file", "head") || cancelled.history("file") ||
        cancelled.apply(Action::Stage, "file") || cancelled.inspect("1") || cancelled.create("Scoped", {}) ||
        cancelled.publish(Publish::Submit, {}))
        return Alpha::Engine::fail("Cancelled version control request started");
    std::error_code ec;
    auto folder = std::filesystem::current_path(ec);
    if (ec) return Alpha::Engine::fail("Cannot check project path handling");
    if (Repository(folder, Provider::Git).verifyWorkspace() || Repository({}, Provider::Perforce).verifyWorkspace())
        return Alpha::Engine::fail("Workspace probe ignored project selection");
    for (auto provider : {Provider::Git, Provider::Perforce}) {
        Repository repo(folder, provider);
        if (repo.read("../outside", "work") || repo.history(".git/config") || repo.apply(Action::Add, "../test") ||
            repo.read("invalid", "--help") || repo.read("invalid", std::string("bad\0name", 8)) || repo.inspect("-i") ||
            repo.inspect("default") || repo.create("empty", {}) || repo.publish(Publish::Shelve, {}))
            return Alpha::Engine::fail("Unsafe version control input");
    }
    return {};
}
} // namespace Editor::Vcs
