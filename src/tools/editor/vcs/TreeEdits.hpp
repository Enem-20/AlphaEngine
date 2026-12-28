#pragma once
#include "OfflineEdits.hpp"

namespace Editor::Vcs {
// The file tree is synchronous. Do no I/O while hovering a drop target, and
// retain only paths and stamps while preflighting a folder. One guard spans
// all transfers and the subsequent update of asset references.
class TreeEdits {
    using Path = std::filesystem::path;
    struct Entry {
        Path path;
        std::uintmax_t bytes{};
        std::filesystem::file_time_type stamp{};
        bool folder{}, readOnly{};

        bool current() const {
            namespace fs = std::filesystem;
            std::error_code ec;
            if (fs::canonical(path, ec) != path || ec) return false;
            auto status = fs::symlink_status(path, ec);
            if (ec) return false;
            if (folder) return fs::is_directory(status);
            return fs::is_regular_file(status) && fs::file_size(path, ec) == bytes && !ec &&
                   fs::last_write_time(path, ec) == stamp && !ec;
        }
    };
    std::vector<Entry> files_;
    const Path& root_;
    OfflineEdits edits_;
    bool enabled_;
    bool deletion_{};
    std::uintmax_t remaining_ = 64u << 20;
    std::size_t entries_ = 4096;

    Status inspect(const Path& path, const Path& target) {
        namespace fs = std::filesystem;
        using Alpha::Engine::fail;
        if (!entries_) return fail("Large Perforce folder. Move or delete smaller selections.");
        --entries_;
        std::error_code ec;
        const auto state = fs::symlink_status(path, ec);
        if (ec || (!fs::is_directory(state) && !fs::is_regular_file(state)) || fs::canonical(path, ec) != path || ec)
            return fail("Perforce tree edits require ordinary files and folders without links");
        if (auto s = OfflineEdits::checkTarget(root_, path); !s) return s;
        if (!target.empty())
            if (auto s = OfflineEdits::checkTarget(root_, target); !s) return s;
        if (fs::is_directory(state)) {
            if (target.empty()) files_.push_back({.path = path, .folder = true});
            return {};
        }
        if (fs::hard_link_count(path, ec) != 1 || ec || state.permissions() == fs::perms::unknown)
            return fail("Cannot move or delete a linked or inaccessible Perforce file");
        constexpr auto writers = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
        const bool readOnly = (state.permissions() & writers) == fs::perms::none;
        if (!readOnly && !target.empty()) return {};
        auto bytes = fs::file_size(path, ec);
        if (ec) return fail("Cannot inspect read-only file size");
        if (readOnly && bytes > remaining_)
            return fail("Read-only originals exceed 64 MiB. Select fewer files or open them in Perforce.");
        if (readOnly) remaining_ -= bytes;
        auto stamp = fs::last_write_time(path, ec);
        if (ec) return fail("Cannot inspect read-only file timestamp");
        files_.push_back({path, bytes, stamp, false, readOnly});
        return {};
    }

  public:
    explicit TreeEdits(const Path& root) : root_(root), enabled_(OfflineEdits::bound(root)) {}
    bool enabled() const { return enabled_; }
    Status prepare(const Path& path, const Path& target = {}) {
        using namespace Alpha::Engine;
        namespace fs = std::filesystem;
        deletion_ = false;
        if (!enabled_) return {};
        files_.clear();
        if (auto s = inspect(path, target); !s) return s;
        std::error_code ec;
        if (fs::is_directory(path, ec)) {
            for (fs::recursive_directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
                auto destination = target.empty() ? Path{} : target / it->path().lexically_relative(path);
                if (auto s = inspect(it->path(), destination); !s) return s;
            }
        }
        if (ec) return fail("Perforce folder changed while checking the selection");
        for (const auto& file : files_) {
            if (!file.readOnly) continue;
            if (!file.current()) return fail("A read-only file changed during the operation. Refresh and retry.");
            auto bytes = readDocumentFile(file.path);
            if (!bytes) return fail(bytes.error());
            if (auto s = edits_.prepare(file.path, *bytes); !s) return s;
        }
        if (!OfflineEdits::bound(root_)) return fail("Perforce workspace changed during tree edit");
        deletion_ = target.empty();
        return {};
    }
    // Delete only checked entries, children first. A new file appearing after
    // preflight must not be swept away by a recursive remove_all.
    Status erase() {
        using Alpha::Engine::fail;
        if (!deletion_) return fail("Check the selected files before deleting");
        deletion_ = false;
        for (auto it = files_.rbegin(); it != files_.rend(); ++it) {
            auto lock = OfflineEdits::checkTarget(root_, it->path);
            std::error_code ec;
            if (!lock || !it->current() || !std::filesystem::remove(it->path, ec) || ec) {
                edits_.commitRemoved();
                if (!lock) return lock;
                return fail(ec ? ec.message()
                               : "Folder changed during deletion. Refresh and review the remaining files.");
            }
        }
        return {};
    }
    void commit() { edits_.commit(); }
};
} // namespace Editor::Vcs
