#pragma once
#include "EditorProject.hpp"

#include "ScrollBar.hpp"
#include <filesystem>
#include <set>

namespace Editor {
class FileTree {
    using Path = std::filesystem::path;
    struct Row {
        Path path;
        std::string name;
        int depth;
        bool folder, link, expanded;
    };
    Path root_{Editor::project.root};
    std::set<Path> expanded_;
    std::vector<Row> rows_;
    std::vector<std::pair<Path, std::filesystem::file_time_type>> watched_;
    Path selection_;
    int first_{}, left_{}, longest_{};
    ScrollBar horizontal_, vertical_;
    Uint64 next_{};
    bool all_{}, refresh_{true};
    bool visible(const Path& path) const {
        if (all_)
            return true;
        const auto name = path.filename().generic_string();
        return !name.starts_with('.') && !(path.parent_path() == root_ && name == "build");
    }
    void scan(const Path& dir, int depth) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto stamp = fs::last_write_time(dir, ec);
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
    void update() {
        if (!refresh_ && SDL_GetTicks() < next_)
            return;
        next_ = SDL_GetTicks() + 800;
        if (!refresh_) {
            std::error_code ec;
            if (std::ranges::none_of(watched_, [&](const auto& item) {
                    return std::filesystem::last_write_time(item.first, ec) != item.second || ec;
                }))
                return;
        }
        rows_.clear();
        watched_.clear();
        scan(root_, 0);
        longest_ = 0;
        for (const auto& row : rows_)
            longest_ = std::max(longest_, std::min(row.depth * 14, 90) + 40 + int(row.name.size()) * 9);
        refresh_ = false;
    }

  public:
    bool active{};
    void refresh() { refresh_ = true; }
    void draw(Surface& ui, int width, int top, auto&& modified, auto&& open) {
        update();
        const int bottom = ui.height - 51;
        Box area{0, top, width, bottom - top};
        const int total = int(rows_.size());
        const int columns = (longest_ + 8) / 9;
        auto visibleRows = [&](int available) {
            int bar = columns > available / 9 ? ScrollBar::thickness : 0;
            return std::max(1, (area.h - bar) / 21);
        };
        int listWidth = width - (total > visibleRows(width) ? ScrollBar::thickness : 0);
        const int count = visibleRows(listWidth);
        if (!ui.gestures.shift) first_ += ui.scroll(area);
        horizontal_.horizontal(ui, {0, top, listWidth, area.h}, std::max(1, listWidth / 9), columns, left_);
        vertical_.vertical(ui, {0, top, width, count * 21}, count, total, first_);
        for (int i = first_; i < std::min(int(rows_.size()), first_ + count); ++i) {
            auto& row = rows_[i];
            Box box{3, top + 21 * (i - first_), listWidth - 6, 21};
            if (row.path == selection_ || ui.hover(box))
                ui.fill(box, row.path == selection_ ? 0x325c87 : 0x444444);
            int x = 7 + std::min(row.depth * 14, 90) - left_ * 9;
            if (row.folder && x >= 0)
                ui.text({x, box.y, 15, 21}, row.expanded ? "-" : "+", 0xe9c988);
            auto name = std::string_view(row.name);
            int label = x + 15;
            while (label < 0 && !name.empty()) {
                name.remove_prefix(1);
                while (!name.empty() && (name.front() & 0xc0) == 0x80) name.remove_prefix(1);
                label += 9;
            }
            ui.text({std::max(0,label), box.y, listWidth - std::max(0,label) - 7, 21}, modified(row.path) ? std::string(name) + " *" : name,
                    row.link ? 0x999999 : row.folder ? 0xe9c988 : 0xdddddd);
            if (ui.click(box)) {
                selection_ = row.path;
                if (row.folder) {
                    if (row.expanded)
                        expanded_.erase(row.path);
                    else
                        expanded_.insert(row.path);
                    if (!row.expanded && i - first_ >= count - 2)
                        first_ = i;
                    refresh();
                } else if (!row.link)
                    open(row.path);
            }
        }
        if (ui.button({4, bottom, 62, 23}, "Refresh"))
            refresh();
        if (ui.button({68, bottom, 48, 23}, "All", all_)) {
            all_ = !all_;
            first_ = 0;
            refresh();
        }
        if (ui.button({118, bottom, width - 122, 23}, "Copy path", false, !selection_.empty()))
            SDL_SetClipboardText(selection_.lexically_relative(root_).generic_string().c_str());
    }
};
}
