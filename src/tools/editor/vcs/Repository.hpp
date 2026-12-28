#pragma once
#include <Alpha/Contracts/Result.hpp>
#include <filesystem>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace Editor::Vcs {
using Alpha::Engine::Result;
using Alpha::Engine::Status;

enum class Provider { Auto, Git, Perforce };
enum class Action { Stage, Unstage, Edit, Add, Reconcile };
enum class Publish { Shelve, Submit };
struct Changelist {
    std::string id, owner, client, description, stamp;
    bool submitted{}, shelved{};
    std::vector<std::string> paths;
    std::string shelfStamp, server;
    std::vector<std::string> actions;
    bool operator==(const Changelist&) const = default;
};
struct Change {
    std::string path, status, from;
    bool staged{}, unstaged{};
    std::string changelist, stamp;
};
struct Revision {
    std::string id, author, date, message;
};
struct Snapshot {
    Provider provider{};
    std::string branch;
    std::vector<Change> changes;
    std::vector<std::string> branches;
};

class Repository {
    std::filesystem::path root_;
    Provider provider_;
    std::stop_token cancel_;
    Result<Provider> resolve();

  public:
    Repository(std::filesystem::path root, Provider provider = Provider::Auto, std::stop_token cancel = {})
        : root_(std::move(root)), provider_(provider), cancel_(cancel) {}
    Provider provider() const {return provider_;}
    // Read-only, cancellable Perforce probe for a background worker. Leaves
    // provider selection, local caches and offline editing permissions alone.
    Status verifyWorkspace() const;
    Result<Snapshot> status();
    Result<Changelist> inspect(const std::string& id);
    Result<Changelist> create(const std::string& description, std::span<const std::string> paths);
    Result<Changelist> publish(Publish action, const Changelist& expected);
    Result<std::vector<Revision>> history(const std::string& path);
    // Up to 64 MiB, exact bytes. Project-relative path. Use "work" for local.
    // Git accepts "index", "head", a branch or a commit. Perforce accepts
    // "have", "head", "#n", "n" and "@changelist". Metadata limit is 16 MiB.
    Result<std::string> read(const std::string& path, const std::string& revision);
    Status apply(Action action, const std::string& path, std::string_view expectedStatus = {},
                 std::string_view stamp = {});
};
} // namespace Editor::Vcs
