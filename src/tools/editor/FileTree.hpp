#pragma once
#include "EditorProject.hpp"

#include "ContextMenu.hpp"
#include "ScrollBar.hpp"
#include "TextInput.hpp"
#include <Alpha/Engine/SaveFile.hpp>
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
    enum class Create { None, File, Folder };
    ContextMenu<Create> menu_;
    static constexpr ContextMenu<Create>::Item actions_[]{
        {"New File", {}, Create::File},
        {"New Folder", {}, Create::Folder}
    };
    Path destination_;
    Create creating_{};
    CodeDocument name_;
    int nameLeft_{};
    int first_{}, left_{}, longest_{};
    ScrollBar horizontal_, vertical_;
    Uint64 next_{};
    bool all_{}, refresh_{true};
    bool reveal_{};

    Status create() {
        namespace fs = std::filesystem;
        const auto& name = name_.text;
        if (name.empty() || name.back() == '.' || name.back() == ' ' ||
            name.find_first_of("/\\:<>|\"?*") != std::string::npos ||
            std::ranges::any_of(name, [](unsigned char c) { return c < 32; }))
            return fail("Enter a valid file or folder name");
        std::error_code ec;
        if (fs::canonical(destination_, ec) != destination_ || ec)
            return fail("The destination folder moved or is a symbolic link");
        const auto path = destination_ / Path(std::u8string_view(
            reinterpret_cast<const char8_t*>(name.data()), name.size()));
        if (creating_ == Create::Folder) {
            if (!fs::create_directory(path, ec))
                return fail(ec ? ec.message() : "File or folder already exists");
        } else if (auto status = createDocumentFile(path, {}); !status)
            return status;
        selection_ = path;
        reveal_ = true;
        cancel();
        refresh();
        return {};
    }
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
    bool naming() const { return creating_ != Create::None; }
    void cancel() {
        menu_.close();
        creating_ = Create::None;
    }
    void input(std::span<const TextInput::Input> events, auto&& report) {
        for (const auto& event : events) {
            if (!event.text.empty()) TextInput::insert(name_, event.text, true);
            else if (event.key.scancode == SDL_SCANCODE_ESCAPE) {
                cancel();
                return;
            } else if (event.key.scancode == SDL_SCANCODE_RETURN || event.key.scancode == SDL_SCANCODE_KP_ENTER) {
                report(create());
                return;
            } else TextInput::edit(name_, event.key, true);
        }
    }
    void draw(Surface& ui, int width, int top, auto&& modified, auto&& open, auto&& report) {
        if (naming()) {
            ui.text({5, top, width - 10, 22}, creating_ == Create::File ? "New File" : "New Folder");
            TextInput::field(ui, {5, top + 23, width - 10, 24}, name_, nameLeft_, true, "Name");
            if (ui.button({5, top + 51, 66, 23}, "Create")) report(create());
            else if (ui.button({75, top + 51, 66, 23}, "Cancel")) cancel();
            return;
        }
        update();
        const int bottom = ui.height - 51;
        Box area{0, top, width, bottom - top};
        const bool context = (ui.gestures.pressed & SDL_BUTTON_RMASK) && ui.hover(area);
        if (context) {
            destination_ = root_;
            menu_.open(int(ui.mouse.x), int(ui.mouse.y));
        }
        const int total = int(rows_.size());
        const int columns = (longest_ + 8) / 9;
        auto visibleRows = [&](int available) {
            int bar = columns > available / 9 ? ScrollBar::thickness : 0;
            return std::max(1, (area.h - bar) / 21);
        };
        int listWidth = width - (total > visibleRows(width) ? ScrollBar::thickness : 0);
        const int count = visibleRows(listWidth);
        if (std::exchange(reveal_, false)) {
            auto row = std::ranges::find(rows_, selection_, &Row::path);
            if (row != rows_.end()) {
                int index = int(row - rows_.begin());
                first_ = std::clamp(first_, std::max(0, index - count + 1), index);
            }
        }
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
            if (context && ui.hover(box)) {
                selection_ = row.path;
                destination_ = row.folder ? row.path : row.path.parent_path();
            }
            const bool clicked = ui.click(box);
            const bool doubleClick = ui.gestures.twice && ui.hover(box);
            if (!menu_.active() && (clicked || doubleClick)) {
                selection_ = row.path;
                if (row.folder) {
                    if (!doubleClick) {
                        if (row.expanded)
                            expanded_.erase(row.path);
                        else
                            expanded_.insert(row.path);
                        if (!row.expanded && i - first_ >= count - 2)
                            first_ = i;
                        refresh();
                    }
                } else if (!row.link && doubleClick)
                    open(row.path);
            }
        }
        if (menu_.active()) {
            creating_ = menu_.draw(ui, area, actions_);
            if (naming()) {
                name_ = {};
                nameLeft_ = 0;
                if (destination_ != root_) expanded_.insert(destination_);
            }
            return;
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
