#pragma once
#include "ProjectTreeModel.hpp"

namespace Editor {
struct FileSelection {
    using Path = ProjectTreeModel::Path;
    using Row = ProjectTreeModel::Row;
    Path selection_;
    Path anchor_;
    std::vector<Path> selected_;
    static bool contains(const Path& parent, const Path& path) {
        auto relative = path.lexically_relative(parent);
        return !relative.empty() && *relative.begin() != "..";
    }

    bool selected(const Path& path) const {
        return std::ranges::find(selected_, path) != selected_.end();
    }

    std::vector<Path> operationSelection(const std::vector<Row>& rows) const {
        std::vector<Path> result;
        for (const auto& path : selected_) {
            const bool nested = std::ranges::any_of(selected_, [&](const Path& parent) {
                if (parent == path || !contains(parent, path))
                    return false;
                auto row = std::ranges::find(rows, parent, &Row::path);
                return row != rows.end() && row->folder;
            });
            if (!nested && std::ranges::find(result, path) == result.end())
                result.push_back(path);
        }
        return result;
    }

    void select(const Path& path, const std::vector<Row>& rows, bool control, bool shift) {
        auto add = [&](const Path& item) {
            if (!selected(item))
                selected_.push_back(item);
        };
        auto anchor = std::ranges::find(rows, anchor_, &Row::path);
        auto target = std::ranges::find(rows, path, &Row::path);
        if (shift && anchor != rows.end() && target != rows.end()) {
            if (!control)
                selected_.clear();
            const int a = int(anchor - rows.begin()), b = int(target - rows.begin());
            for (int i = std::min(a, b); i <= std::max(a, b); ++i)
                add(rows[i].path);
            selection_ = path;
            return;
        }
        if (control) {
            auto found = std::ranges::find(selected_, path);
            if (found == selected_.end()) {
                selected_.push_back(path);
                anchor_ = path;
                selection_ = path;
            } else {
                selected_.erase(found);
                if (selection_ == path)
                    selection_ = selected_.empty() ? Path{} : selected_.back();
                if (selected_.empty())
                    anchor_.clear();
            }
            return;
        }
        selected_ = {path};
        selection_ = anchor_ = path;
    }

    void replace(std::vector<Path> paths) {
        selected_ = std::move(paths);
        anchor_ = selection_ = selected_.empty() ? Path{} : selected_.back();
    }
};
}
