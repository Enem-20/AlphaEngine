#pragma once

#include "ProjectLocation.hpp"
#include <algorithm>
#include <cstdlib>
#include <vector>

namespace Editor {
class ProjectBrowser {
    using Path = std::filesystem::path;

  public:
    struct Folder {
        Path path;
        std::string name;
        bool project;
    };

  private:
    Path directory_;
    std::vector<Folder> folders_;
    bool project_{};

  public:
    static std::string display(const Path& path) {
        auto utf8 = path.u8string();
        return {utf8.begin(), utf8.end()};
    }

    static Path home() {
        if (auto* home = std::getenv("HOME"); home && *home) return home;
        if (auto* profile = std::getenv("USERPROFILE"); profile && *profile) return profile;
        return {};
    }

    // When launched from a local engine build, show sibling projects first.
    static Path initial() {
        std::error_code ec;
        auto cwd = std::filesystem::current_path(ec);
        if (ec) return home();
        auto folder = cwd;
        for (int depth = 0; depth < 7 && folder != folder.root_path(); ++depth, folder = folder.parent_path())
            if (std::filesystem::is_regular_file(folder / "src/tools/editor/Main.cpp", ec)) return folder.parent_path();
        return cwd;
    }

    Path resolve(std::string_view text) const {
        if (text.size() > 1 && text.front() == '"' && text.back() == '"') text = text.substr(1, text.size() - 2);
        if (text.empty()) return {};
        Path path(std::u8string(text.begin(), text.end()));
        if (path == "~") return home();
        if (text.starts_with("~/")) path = home() / path.lexically_relative("~");
        return directory_ / path;
    }

    // Never rescan directories or probe recent drives during a frame.
    Alpha::Engine::Status visit(Path folder) {
        namespace fs = std::filesystem;
        using Alpha::Engine::fail;
        std::error_code ec;
        if (folder.filename() == ProjectLocation::marker && fs::is_regular_file(folder, ec))
            folder = folder.parent_path();
        auto absolute = fs::canonical(folder, ec);
        if (ec || !fs::is_directory(absolute, ec)) return fail("Folder unavailable. Check the path and permissions.");
        std::vector<Folder> folders;
        for (fs::directory_iterator i(absolute, ec), end; !ec && i != end; i.increment(ec)) {
            std::error_code skip;
            if (!i->is_directory(skip)) continue;
            auto name = display(i->path().filename());
            if (name.starts_with('.')) continue;
            folders.push_back({i->path(), std::move(name), ProjectLocation::containsProject(i->path())});
        }
        if (ec) return fail("Cannot list this folder. Check permissions.");
        std::ranges::sort(folders, [](const auto& a, const auto& b) {
            if (a.project != b.project) return a.project;
            return a.name < b.name;
        });
        directory_ = std::move(absolute);
        project_ = ProjectLocation::containsProject(directory_);
        folders_ = std::move(folders);
        return {};
    }
    const auto& directory() const { return directory_; }
    const auto& folders() const { return folders_; }
    bool isProject() const { return project_; }
};
} // namespace Editor
