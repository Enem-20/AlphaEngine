#pragma once
#include "FileMoves.hpp"
#include <functional>
#include <set>
#include <span>

namespace Editor {
class FileOperations {
    using Path = ProjectTreeModel::Path;
    using Row = ProjectTreeModel::Row;
    ProjectTreeModel& model_;
public:
    using Check = std::function<Status(std::span<const Path>)>;
    explicit FileOperations(ProjectTreeModel& model, Check check = {}) : model_(model), check_(std::move(check)) {}
    Status rename(const Path& source, std::string_view name, Path& target, auto&& moved) {
        auto leaf = ProjectTreeModel::entryName(name);
        if (!leaf) return fail(leaf.error());
        FileMoves::Entry entry{source, source.parent_path() / *leaf};
        if (auto status = moved(model_, FileMoves::Batch(&entry, 1)); !status) return status;
        target = std::move(entry.second);
        return {};
    }
    bool actionable(const std::vector<Path>& paths, auto&& modified) const {
        if (paths.empty())
            return false;
        return std::ranges::none_of(paths, modified);
    }

    bool canMoveEntries(const std::vector<Path>& paths, const Path& destination, auto&& modified) const {
        if (!actionable(paths, modified) ||
            !std::ranges::all_of(paths, [&](const Path& path) { return model_.canMove(path, destination); }))
            return false;
        for (std::size_t i = 0; i < paths.size(); ++i)
            for (std::size_t j = i + 1; j < paths.size(); ++j)
                if (paths[i].filename() == paths[j].filename())
                    return false;
        return true;
    }

    bool canCopyEntries(const std::vector<Path>& paths, const Path& destination, auto&& modified) const {
        return actionable(paths, modified) &&
               std::ranges::all_of(paths, [&](const Path& path) { return model_.canCopy(path, destination); });
    }

    bool moveEntries(const std::vector<Path>& sources, const Path& destination, auto&& modified,
                     auto&& report, auto&& moved, auto&& accept) {
        if (!canMoveEntries(sources, destination, modified)) {
            report(fail("One or more selected entries cannot be moved there"));
            return false;
        }
        std::vector<FileMoves::Entry> moves;
        moves.reserve(sources.size());
        for (const auto& source : sources) moves.emplace_back(source, destination / source.filename());
        if (auto status = moved(model_, FileMoves::Batch(moves)); !status) {
            report(std::move(status));
            return false;
        }
        std::vector<Path> targets;
        targets.reserve(moves.size());
        for (auto& entry : moves) targets.push_back(std::move(entry.second));
        accept(std::move(targets));
        return true;
    }

    void copyEntries(const std::vector<Path>& sources, const Path& destination, auto&& modified, auto&& report, auto&& accept) {
        if (!canCopyEntries(sources, destination, modified)) {
            report(fail("One or more selected entries cannot be copied there"));
            return;
        }
        std::vector<Path> copied;
        std::set<Path> folders;
        for (const auto& source : sources) {
            Path target;
            if (auto status = model_.copy(source, destination, target); !status) {
                std::string rollbackError;
                for (auto it = copied.rbegin(); it != copied.rend(); ++it)
                    if (auto rollback = model_.remove(*it, folders.contains(*it)); !rollback) {
                        if (!rollbackError.empty()) rollbackError += " / ";
                        rollbackError += rollback.error();
                    }
                report(fail(rollbackError.empty() ? status.error()
                                                  : status.error() + " / Rollback failed: " + rollbackError));
                return;
            }
            std::error_code ec;
            if (std::filesystem::is_directory(target, ec)) folders.insert(target);
            copied.push_back(std::move(target));
        }
        accept(std::move(copied));
    }

    void remove(const std::vector<Path>& paths, auto&& protectedEntry, auto&& report, auto&& removed, auto&& erase) {
        if (!actionable(paths, protectedEntry)) {
            report(fail("Save or close documents using selected entries before deleting them"));
        } else if (auto status = check(paths); !status) {
            report(std::move(status));
        } else {
            for (const auto& path : paths) {
                auto row = std::ranges::find(model_.rows(), path, &Row::path);
                if (row == model_.rows().end() || row->link) {
                    report(fail("Selection changed. Refresh and try again"));
                    break;
                }
                if (auto status = model_.remove(path, row->folder); !status) {
                    report(std::move(status));
                    break;
                }
                erase(path);
                if (auto status = removed(path); !status) {
                    report(std::move(status));
                    break;
                }
            }
        }
    }
private:
    Check check_;
    Status check(std::span<const Path> paths) const { return check_ ? check_(paths) : Status{}; }
};
}
