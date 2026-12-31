#pragma once

#include <Alpha/Contracts/IO.hpp>
#include "EditorProject.hpp"
#include "PlatformProfiles.hpp"
#include <Alpha/Contracts/Result.hpp>
#include <algorithm>
#include <vector>

namespace Editor {
class BuildCleanup {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    Path root_, module_;
    std::vector<Path> paths_;
    bool profilesOnly_{};

    static bool profileName(const Path& directory) {
        const auto file = directory.filename().generic_string();
        constexpr std::string_view prefix = "editor-game-", suffix = "-release";
        if (file == "editor-game-release") return true;
        if (!file.starts_with(prefix) || !file.ends_with(suffix) || file.size() <= prefix.size() + suffix.size())
            return false;
        return PlatformProfiles::identifier(std::string_view(file).substr(prefix.size(), file.size() - prefix.size() - suffix.size()));
    }
    static bool localDirectory(const Path& path) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::is_directory(fs::symlink_status(path, ec)) || ec) return false;
        const auto full = fs::absolute(path, ec);
        return !ec && fs::canonical(path, ec) == full.lexically_normal() && !ec;
    }
    bool profilePath(const Path& dir) const {
        namespace fs = std::filesystem;
        if (dir.parent_path() != root_ / "build" || !profileName(dir) || active(dir)) return false;
        std::error_code ec;
        if (!module_.empty() && fs::equivalent(module_, dir, ec)) return false;
        return true;
    }

    bool owned(const Path& dir) const {
        namespace fs = std::filesystem;
        const auto base = root_ / "build";
        if (dir.parent_path() != base && dir.parent_path() != base / "groups") return false;
        if (dir.filename().empty() || dir.filename() == "." || dir.filename() == "..") return false;
        std::error_code ec;
        if (!localDirectory(dir)) return false;
        if (profilesOnly_) {
            if (!profilePath(dir)) return false;
            auto files = dir / "CMakeFiles";
            if (fs::symlink_status(files, ec).type() != fs::file_type::not_found && !localDirectory(files)) return false;
        }
        const auto cache = dir / "CMakeCache.txt";
        if (!fs::is_regular_file(fs::symlink_status(cache, ec)) || ec) return false;
        if (profilesOnly_ && (fs::hard_link_count(cache, ec) != 1 || ec)) return false;
        Alpha::IO::InputFile input(cache);
        constexpr std::string_view prefix = "CMAKE_HOME_DIRECTORY:INTERNAL=";
        constexpr std::string_view location = "CMAKE_CACHEFILE_DIR:INTERNAL=";
        bool matched = false;
        for (std::string line; Alpha::IO::getline(input, line);) {
            if (line.ends_with('\r')) line.pop_back();
            if (line.starts_with(prefix)) {
                if (matched || line.contains('\0') || !fs::equivalent(root_, Path(line.substr(prefix.size())), ec) || ec)
                    return false;
                matched = true;
            } else if (profilesOnly_ && line.starts_with(location)) {
                if (line.contains('\0') || !fs::equivalent(dir, Path(line.substr(location.size())), ec) || ec)
                    return false;
            }
        }
        return matched && input.eof() && !input.bad();
    }

    Status remove(const Path& dir) const {
        namespace fs = std::filesystem;
        std::error_code ec;
        std::vector<Path> children;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            auto file = it->path().filename();
            if (file == "CMakeCache.txt") continue;
            if (!profilesOnly_ && (file == "editor.layout" || file == "editor.dock" || file == "dialogue-layout")) continue;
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
    Status select(const std::vector<Path>& directories) {
        namespace fs = std::filesystem;
        profilesOnly_ = true;
        paths_.clear();
        std::vector<Path> selected;
        std::error_code ec;
        const auto base = root_ / "build";
        if (!localDirectory(root_)) return Alpha::Engine::fail("Expected a local project directory");
        if (fs::symlink_status(base, ec).type() != fs::file_type::not_found && !localDirectory(base))
            return Alpha::Engine::fail("Expected a local build directory");
        for (const auto& dir : directories) {
            if (!profilePath(dir)) return Alpha::Engine::fail("Not a standalone game profile - " + label(dir));
            if (fs::symlink_status(dir, ec).type() == fs::file_type::not_found) continue;
            if (!localDirectory(dir)) return Alpha::Engine::fail("Expected a local build directory - " + label(dir));
            if (fs::is_empty(dir, ec) && !ec) continue;
            if (ec || !owned(dir)) return Alpha::Engine::fail("Unverified game build directory - " + label(dir));
            if (std::ranges::find(selected, dir) == selected.end()) selected.push_back(dir);
        }
        paths_ = std::move(selected);
        return {};
    }
    Status scan() {
        namespace fs = std::filesystem;
        profilesOnly_ = false;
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
            if (!owned(path)) return Alpha::Engine::fail("Build directory changed - " + label(path));
            if (auto result = remove(path); !result) return result;
        }
        return {};
    }
};
}
