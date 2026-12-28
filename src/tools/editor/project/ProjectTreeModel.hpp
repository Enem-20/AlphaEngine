#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include "../core/FileStamp.hpp"
#include "../core/Time.hpp"
#include "../vcs/TreeEdits.hpp"
#include <algorithm>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Editor {
class ProjectTreeModel {
  public:
    using Path = std::filesystem::path;
    struct Row {
        Path path;
        std::string name;
        int depth;
        bool folder, link, expanded;
    };

  private:
    friend struct FileMoves;
    Path root_;
    std::set<Path> expanded_;
    std::vector<Row> rows_;
    std::vector<std::pair<Path, std::filesystem::file_time_type>> watched_;
    std::uint64_t next_{};
    bool all_{}, refresh_{true};

    bool visible(const Path& path) const {
        if (path.parent_path() == root_ && path.filename() == "asset-guids.json") return false;
        if (all_)
            return true;
        const auto name = path.filename().generic_string();
        return !name.starts_with('.') && !(path.parent_path() == root_ && name == "build");
    }
    static bool contains(const Path& parent, const Path& path) {
        auto relative = path.lexically_relative(parent);
        return !relative.empty() && *relative.begin() != "..";
    }
    bool inside(const Path& path) const { return contains(root_, path); }
    void relocateExpanded(const Path& source, const Path& target) {
        std::set<Path> updated;
        for (const auto& path : expanded_) {
            if (!contains(source, path)) {
                updated.insert(path);
                continue;
            }
            auto relative = path.lexically_relative(source);
            updated.insert(relative == Path(".") ? target : target / relative);
        }
        expanded_ = std::move(updated);
    }
    void forgetExpanded(const Path& path) {
        std::erase_if(expanded_, [&](const Path& entry) { return contains(path, entry); });
    }
    bool projectEntry(const Path& path) const {
        namespace fs = std::filesystem;
        if (path == root_ || !inside(path))
            return false;
        std::error_code ec;
        if (fs::canonical(path, ec) != path || ec)
            return false;
        auto status = fs::symlink_status(path, ec);
        return !ec && (fs::is_regular_file(status) || fs::is_directory(status));
    }
    bool projectDirectory(const Path& path) const {
        namespace fs = std::filesystem;
        if (path != root_ && !inside(path))
            return false;
        std::error_code ec;
        return fs::canonical(path, ec) == path && !ec && fs::is_directory(fs::symlink_status(path, ec)) && !ec;
    }
    static bool occupied(const Path& path) {
        std::error_code ec;
        auto status = std::filesystem::symlink_status(path, ec);
        return !ec && status.type() != std::filesystem::file_type::not_found;
    }
    static Path copyTarget(const Path& source, const Path& destination) {
        auto target = destination / source.filename();
        if (!occupied(target))
            return target;
        const auto stem = source.stem().u8string();
        const auto extension = source.extension().u8string();
        for (std::size_t n = 1;; ++n) {
            std::string suffix = n == 1 ? " - Copy" : " - Copy (" + std::to_string(n) + ")";
            auto encoded = std::u8string(reinterpret_cast<const char8_t*>(suffix.data()), suffix.size());
            target = destination / Path(stem + encoded + extension);
            if (!occupied(target))
                return target;
        }
    }
    static Status copyDirectory(const Path& source, const Path& target) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::create_directory(target, ec))
            return fail(ec ? ec.message() : "An entry with that name already exists");
        auto cleanup = [&](std::string message) {
            std::error_code cleanupError;
            fs::remove_all(target, cleanupError);
            if (cleanupError)
                message += " / Cannot remove partial copy: " + cleanupError.message();
            return fail(std::move(message));
        };
        for (fs::recursive_directory_iterator i(source, ec), end; !ec && i != end; i.increment(ec)) {
            auto relative = i->path().lexically_relative(source);
            auto destination = target / relative;
            auto status = i->symlink_status(ec);
            if (ec)
                break;
            if (fs::is_directory(status))
                fs::create_directory(destination, ec);
            else if (fs::is_symlink(status))
                fs::copy_symlink(i->path(), destination, ec);
            else if (fs::is_regular_file(status))
                fs::copy_file(i->path(), destination, fs::copy_options::none, ec);
            else
                ec = std::make_error_code(std::errc::operation_not_supported);
            if (ec)
                break;
        }
        if (ec)
            return cleanup("Cannot copy folder: " + ec.message());
        return {};
    }
    void scan(const Path& dir, int depth) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto stamp = fileStamp(dir, ec);
        if (ec)
            return;
        watched_.emplace_back(dir, stamp);
        std::vector<Row> children;
        for (fs::directory_iterator i(dir, fs::directory_options::skip_permission_denied, ec), end;
             !ec && i != end; i.increment(ec)) {
            auto& path = i->path();
            if (!visible(path))
                continue;
            std::error_code error;
            auto status = i->symlink_status(error);
            if (error)
                continue;
            bool folder = fs::is_directory(status);
            children.push_back({path, path.filename().generic_string(), depth, folder,
                                fs::is_symlink(status), folder && expanded_.contains(path)});
        }
        std::ranges::sort(children, [](const auto& a, const auto& b) {
            return a.folder != b.folder ? a.folder : a.name < b.name;
        });
        for (auto& child : children) {
            bool expanded = child.expanded;
            rows_.push_back(std::move(child));
            if (expanded) {
                auto path = rows_.back().path;
                scan(path, depth + 1);
            }
        }
    }

  public:
    explicit ProjectTreeModel(Path root) : root_(std::move(root)) {}

    const Path& root() const { return root_; }
    const std::vector<Row>& rows() const { return rows_; }
    bool all() const { return all_; }
    void refresh() { refresh_ = true; }
    void showAll(bool value) {
        all_ = value;
        refresh();
    }
    void toggle(const Path& path) {
        if (!expanded_.erase(path))
            expanded_.insert(path);
        refresh();
    }
    void expand(const Path& path) {
        if (path != root_ && expanded_.insert(path).second)
            refresh();
    }

    static Result<Path> entryName(std::string_view name) {
        if (name.empty() || name.back() == '.' || name.back() == ' ' ||
            name.find_first_of("/\\:<>|\"?*") != std::string_view::npos ||
            std::ranges::any_of(name, [](unsigned char c) { return c < 32; }))
            return fail("Enter a valid file or folder name");
        return Path(std::u8string_view(reinterpret_cast<const char8_t*>(name.data()), name.size()));
    }
    Status create(const Path& destination, std::string_view name, bool folder, Path& created) {
        namespace fs = std::filesystem;
        auto leaf = entryName(name);
        if (!leaf) return fail(leaf.error());
        std::error_code ec;
        if (!projectDirectory(destination))
            return fail("The destination folder moved or is a symbolic link");
        auto path = destination / *leaf;
        if (path == root_ / "asset-guids.json") return fail("Reserved asset registry name");
        if (folder) {
            if (!fs::create_directory(path, ec))
                return fail(ec ? ec.message() : "File or folder already exists");
        } else if (auto status = createDocumentFile(path, {}); !status) {
            return status;
        }
        created = std::move(path);
        refresh();
        return {};
    }

    bool canMove(const Path& source, const Path& destination) const {
        return bool(moveTarget(source, destination, source.filename()));
    }

    bool canCopy(const Path& source, const Path& destination) const {
        return bool(checkTransfer(source, destination));
    }

    Status importFile(const Path& source, const Path& destination, Path& copied) {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (source.filename() == "asset-guids.json") return fail("Cannot import an asset registry");
        if (!projectDirectory(destination) || !fs::is_regular_file(fs::symlink_status(source, ec)) || ec)
            return fail("Drop a regular file into a project folder");
        auto target = copyTarget(source, destination);
        if (!fs::copy_file(source, target, fs::copy_options::none, ec))
            return fail(ec ? "Cannot copy file: " + ec.message() : "Cannot create file copy");
        copied = std::move(target);
        refresh();
        return {};
    }

    Status copy(const Path& source, const Path& destination, Path& copied) {
        auto folder = checkTransfer(source, destination);
        if (!folder) return fail(folder.error());
        if (!*folder) return importFile(source, destination, copied);
        auto target = copyTarget(source, destination);
        if (auto status = copyDirectory(source, target); !status)
            return status;
        copied = std::move(target);
        refresh();
        return {};
    }

    Status move(const Path& source, const Path& destination, Path& moved) {
        return relocate(source, destination, source.filename(), moved);
    }
    Status rename(const Path& source, std::string_view name, Path& moved) {
        auto leaf = entryName(name);
        if (!leaf) return fail(leaf.error());
        return relocate(source, source.parent_path(), *leaf, moved);
    }

    Status transfer(const Path& source, const Path& target) {
        Path result;
        return relocate(source, target.parent_path(), target.filename(), result);
    }

  private:
    Result<bool> checkTransfer(const Path& source, const Path& destination) const {
        if (!projectDirectory(destination))
            return fail("The destination folder moved or is a symbolic link");
        if (!projectEntry(source))
            return fail("Only regular project files and folders can be transferred");
        std::error_code ec;
        const bool folder = std::filesystem::is_directory(source, ec);
        if (ec) return fail(ec.message());
        if (folder) {
            auto relative = destination.lexically_relative(source);
            if (!relative.empty() && *relative.begin() != "..")
                return fail("A folder cannot be copied or moved into itself");
        }
        return folder;
    }

    Result<Path> moveTarget(const Path& source, const Path& destination, const Path& leaf) const {
        namespace fs = std::filesystem;
        if (auto check = checkTransfer(source, destination); !check) return fail(check.error());
        auto target = destination / leaf;
        if (target == root_ / "asset-guids.json" || source == root_ / "asset-guids.json")
            return fail("Cannot move the asset registry");
        if (target == source) return fail("The entry is already in that folder");
        std::error_code ec;
        auto status = fs::symlink_status(target, ec);
        if (!ec && status.type() != fs::file_type::not_found)
            return fail("An entry with that name already exists");
        if (ec && ec != std::errc::no_such_file_or_directory) return fail(ec.message());
        return target;
    }

    Status relocate(const Path& source, const Path& destination, const Path& leaf, Path& moved) {
        Vcs::TreeEdits edits(root_);
        auto status = relocate(source, destination, leaf, moved, &edits);
        if (status) edits.commit();
        return status;
    }

    Status relocate(const Path& source, const Path& destination, const Path& leaf, Path& moved, Vcs::TreeEdits* edits) {
        namespace fs = std::filesystem;
        auto checked = moveTarget(source, destination, leaf);
        if (!checked) return fail(checked.error());
        auto& target = *checked;
        if (edits && edits->enabled()) {
            if (auto s = edits->prepare(source, target); !s) return s;
            if (auto s = moveTarget(source, destination, leaf); !s) return fail(s.error());
        }
        std::error_code ec;
        fs::rename(source, target, ec);
        if (ec)
            return fail("Cannot move entry: " + ec.message());
        relocateExpanded(source, target);
        moved = std::move(target);
        refresh();
        return {};
    }

  public:
    Status remove(const Path& path, bool folder) {
        namespace fs = std::filesystem;
        if (!projectEntry(path))
            return fail("Only project files and folders can be deleted");
        std::error_code ec;
        if (folder != fs::is_directory(path, ec) || ec)
            return fail("Entry type changed. Refresh and try again");
        Vcs::TreeEdits edits(root_);
        if (auto s = edits.prepare(path); !s) return s;
        if (edits.enabled()) {
            if (auto s = edits.erase(); !s) {
                refresh();
                return s;
            }
        } else if (!(folder ? fs::remove_all(path, ec) : fs::remove(path, ec)) || ec)
            return fail(ec ? ec.message() : "The entry no longer exists");
        edits.commit();
        forgetExpanded(path);
        refresh();
        return {};
    }

    bool update() {
        if (!refresh_ && ticks() < next_)
            return false;
        next_ = ticks() + 800;
        if (!refresh_) {
            std::error_code ec;
            if (std::ranges::none_of(watched_, [&](const auto& item) {
                    return fileStamp(item.first, ec) != item.second || ec;
                }))
                return false;
        }
        rows_.clear();
        watched_.clear();
        scan(root_, 0);
        refresh_ = false;
        return true;
    }
};
}
