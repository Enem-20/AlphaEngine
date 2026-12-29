#pragma once

#include "AssetFingerprint.hpp"
#include "Repository.hpp"
#include <chrono>

namespace Editor::Vcs {
// Recovery copies are not revision cache entries. Keep them out of the
// workspace and never prune or overwrite a previous recovery directory.
struct RevertBackup {
    using Path = std::filesystem::path;
    static Result<Path> save(const Path& root, const Path& archive, std::span<const Change> changes,
                             std::stop_token stop = {}) {
        namespace fs = std::filesystem;
        using Alpha::Engine::fail;
        Path folder;
        std::error_code ec;
        for (const auto& c : changes) {
            if (stop.stop_requested()) return fail("Cancelled before revert");
            if (c.status != "edit") continue; // adds are kept, deletes have no local contents
            const Path name = fs::path(std::u8string_view(reinterpret_cast<const char8_t*>(c.path.data()), c.path.size()));
            const auto source = root / name;
            if (name.has_root_path() || !name.has_filename() || *name.begin() == ".." ||
                name.lexically_normal() != name || fs::canonical(source, ec) != source || ec ||
                !fs::is_regular_file(source, ec) || ec || fs::hard_link_count(source, ec) != 1 || ec)
                return fail("Cannot back up unsafe path: " + c.path);
            if (folder.empty()) {
                auto base = fs::weakly_canonical(archive, ec);
                auto relative = base.lexically_relative(root);
                if (archive.empty() || ec || !base.is_absolute() || base != archive ||
                    (!relative.empty() && *relative.begin() != ".."))
                    return fail("Revert requires a recovery directory outside the project");
                fs::create_directories(base / "revert", ec);
                if (ec || fs::canonical(base / "revert", ec) != base / "revert" || ec)
                    return fail("Cannot create recovery directory");
                folder = base / "revert" / std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
                if (!fs::create_directory(folder, ec) || ec) return fail("Cannot create unique recovery directory");
                fs::permissions(folder, fs::perms::owner_all, fs::perm_options::replace, ec);
                if (ec) return fail("Cannot protect recovery files");
            }
            const auto destination = folder / name;
            fs::create_directories(destination.parent_path(), ec);
            if (ec || !fs::copy_file(source, destination, fs::copy_options::none, ec) || ec)
                return fail("Backup failed. Nothing reverted: " + c.path);
            auto saved = AssetFingerprint::read(destination);
            auto current = AssetFingerprint::read(source);
            if (!saved || !current || saved->size != current->size || saved->digest != current->digest)
                return fail("Cannot verify recovery copy: " + c.path);
        }
        return folder;
    }
};
} // namespace Editor::Vcs
