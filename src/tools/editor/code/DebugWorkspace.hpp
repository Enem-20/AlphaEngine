#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/LuaDebug.hpp>
#include <chrono>
#include <filesystem>
#include <utility>

namespace Editor {
class DebugWorkspace {
    using Path = std::filesystem::path;
    Path root_, folder_;

  public:
    const Path& root() const { return root_; }
    const Path& folder() const { return folder_; }
    Path retire() { return std::exchange(folder_, {}); }

    Alpha::Engine::Status create(const Path& root, const Path& binary) {
        namespace fs = std::filesystem;
        std::error_code ec;
        root_ = fs::canonical(root, ec);
        if (ec || !fs::is_directory(root_, ec)) return Alpha::Engine::fail("Missing project directory");
        if (!binary.is_absolute()) return Alpha::Engine::fail("Expected absolute debug paths");
        const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
        auto folder = binary.parent_path().parent_path() / ("session-" + std::to_string(id));
        if (!fs::create_directory(folder, ec)) return Alpha::Engine::fail("Cannot create debugger session");
        folder_ = std::move(folder);
        return {};
    }
    static void cleanup(const Path& folder) {
        if (folder.empty()) return;
        Alpha::LuaDebug::cleanup(folder);
        std::error_code ec;
        std::filesystem::remove(folder, ec);
    }
    Path source(const Path& file) const {
        namespace fs = std::filesystem;
        if (file.empty()) return {};
        std::error_code ec;
        auto path = fs::weakly_canonical(root_ / file, ec);
        auto rel = path.lexically_relative(root_);
        if (ec || rel.empty() || *rel.begin() == ".." || !fs::is_regular_file(path, ec)) return {};
        return path;
    }
};
}
