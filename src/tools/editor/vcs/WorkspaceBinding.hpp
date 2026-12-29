#pragma once
#include "LocalChanges.hpp"
#include "OfflineEdits.hpp"
#include <cstdlib>
#include <fstream>
#include <thread>

namespace Editor::Vcs {
// Local settings describe a project. A global P4CLIENT, an ignore file or a
// missing git executable alone must never make unrelated files writable.
class WorkspaceBinding {
    using Path = std::filesystem::path;
    std::jthread startup_, access_;

    static bool declaresClient(const Path& file) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::is_regular_file(fs::symlink_status(file, ec)) || ec || fs::file_size(file, ec) > 65536 || ec)
            return false;
        std::ifstream stream(file);
        std::string line;
        while (std::getline(stream, line)) {
            auto start = line.find_first_not_of(" \t");
            if (start == std::string::npos) continue;
            auto text = std::string_view(line).substr(start);
            if (!text.starts_with("P4CLIENT")) continue;
            const auto pos = text.find_first_not_of(" \t", 8);
            if (pos == text.npos || text[pos] != '=') continue;
            const auto value = text.find_first_not_of(" \t\r", pos + 1);
            return value != text.npos && text[value] != '#';
        }
        return false;
    }

  public:
    static Provider local(const Path& root, Path config = {}) {
        namespace fs = std::filesystem;
        if (config.empty())
            if (const auto* name = std::getenv("P4CONFIG")) config = name;
        if (config.empty() || config.has_parent_path() || config == "." || config == "..") config = ".p4config";
        bool scoped = false;
        for (auto dir = root; !dir.empty(); dir = dir.parent_path()) {
            std::error_code ec;
            if (fs::exists(dir / ".git", ec)) return Provider::Git;
            if (!scoped && dir != dir.root_path()) scoped = declaresClient(dir / config);
            if (dir == dir.root_path()) break;
        }
        return scoped ? Provider::Perforce : Provider::Auto;
    }

    static Status verify(const Path& root, Repository& repo) {
        if (auto s = repo.verifyWorkspace(); !s) return s;
        if (OfflineEdits::sameWorkspace(root)) return {};
        auto status = OfflineEdits::set(root, true);
        if (!status) OfflineEdits::protectUnavailable(root);
        return status;
    }
    // Once the editor is interactive all status checks run off the UI thread.
    void beginEdits(const Path& root) {
        access_ = {};
        access_ = OfflineEdits::startAccess(root, [root](const auto& paths, std::stop_token stop) {
            return Repository(root, Provider::Perforce, stop).editAccess(paths);
        });
    }

    // A previous explicit Perforce binding survives restarts, including
    // projects with a Git checkout alongside their Perforce configuration.
    void start(const Path& root, bool background = true) {
        // Project changes must finish cancellation before the old worker
        // could reactivate a previous workspace.
        access_ = {};
        if (startup_.joinable()) startup_ = std::jthread{};
        auto hint = local(root);
        bool known = OfflineEdits::enabled(root);
        if (!known && hint == Provider::Git) {
            OfflineEdits::release();
            return;
        }
        if (!known && hint == Provider::Perforce) {
            known = bool(OfflineEdits::set(root, true));
            if (!known) OfflineEdits::protectUnavailable(root);
        }
        // Non-interactive synchronisation may verify a pending write before
        // a UI exists. Reading a file never requests a checkout.
        if (known && !background)
            OfflineEdits::startupCheck([](const Path& directory, std::span<const std::string> files) {
                return Repository(directory, Provider::Perforce).editAccess(files);
            });
        if (!background) return;
        startup_ = std::jthread([root, known](std::stop_token stop) {
            if (!known) {
                Repository repo(root, Provider::Perforce, stop);
                if (!verify(root, repo)) return;
            }
            // Establish the local baseline even when the changes panel has
            // never been opened. A missing depot must not delay startup.
            if (!stop.stop_requested()) LocalChanges(root, LocalArchive(root), stop).initialize();
        });
    }
};
} // namespace Editor::Vcs
