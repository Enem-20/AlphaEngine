#pragma once

#include "EditorProject.hpp"
#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <vector>

namespace Editor {
class BuildCleanup {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    Path root_, module_;
    std::vector<Path> paths_;

    bool owned(const Path& dir) const {
        namespace fs = std::filesystem;
        const auto base = root_ / "build";
        if (dir.parent_path() != base && dir.parent_path() != base / "groups") return false;
        if (dir.filename().empty() || dir.filename() == "." || dir.filename() == "..") return false;
        std::error_code ec;
        for (const auto& path : {base, dir.parent_path(), dir})
            if (!fs::is_directory(fs::symlink_status(path, ec)) || ec) return false;
        const auto cache = dir / "CMakeCache.txt";
        if (!fs::is_regular_file(fs::symlink_status(cache, ec)) || ec) return false;
        std::ifstream input(cache);
        constexpr std::string_view prefix = "CMAKE_HOME_DIRECTORY:INTERNAL=";
        for (std::string line; std::getline(input, line);)
            if (line.starts_with(prefix))
                return fs::equivalent(root_, Path(line.substr(prefix.size())), ec) && !ec;
        return false;
    }

    static Status remove(const Path& dir) {
        namespace fs = std::filesystem;
        std::error_code ec;
        std::vector<Path> children;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            auto file = it->path().filename();
            if (file != "editor.layout" && file != "dialogue-layout" && file != "CMakeCache.txt")
                children.push_back(it->path());
        }
        for (const auto& path : children) {
            if (ec) break;
            fs::remove_all(path, ec);
        }
        if (!ec) fs::remove(dir / "CMakeCache.txt", ec);
        if (!ec && fs::is_empty(dir, ec) && !ec) fs::remove(dir, ec);
        if (ec) return Alpha::Engine::fail("Cannot clean " + dir.string() + " - " + ec.message());
        return {};
    }

  public:
    explicit BuildCleanup(const EditorProject& project) : root_(project.root), module_(project.build) {}
    const auto& paths() const { return paths_; }
    bool exits() const { return std::ranges::any_of(paths_, [&](const Path& path) { return active(path); }); }
    bool active(const Path& path) const { return path == module_; }
    std::string label(const Path& path) const { return path.lexically_relative(root_).generic_string(); }
    Status scan() {
        namespace fs = std::filesystem;
        paths_.clear();
        const auto base = root_ / "build";
        std::error_code ec;
        for (const auto& parent : {base, base / "groups"}) {
            auto info = fs::symlink_status(parent, ec);
            if (info.type() == fs::file_type::not_found) continue;
            if (!fs::is_directory(info)) {
                if (parent == base) return Alpha::Engine::fail("Expected a local build directory");
                continue;
            }
            for (fs::directory_iterator it(parent, ec), end; !ec && it != end; it.increment(ec))
                if (it->path() != base / "groups" && owned(it->path())) paths_.push_back(it->path());
            if (ec) return Alpha::Engine::fail("Cannot list build directories - " + ec.message());
        }
        std::ranges::sort(paths_);
        return {};
    }
    void retain(auto&& selected) {
        std::erase_if(paths_, [&](const auto& path) { return !selected(path); });
    }
    Status run(auto&& progress) const {
        if (paths_.empty()) return Alpha::Engine::fail("No builds selected");
        for (const auto& path : paths_)
            if (!owned(path)) return Alpha::Engine::fail("Build directory changed - " + label(path));
        for (const auto& path : paths_) {
            progress(label(path));
            if (auto result = remove(path); !result) return result;
        }
        return {};
    }
};
}
