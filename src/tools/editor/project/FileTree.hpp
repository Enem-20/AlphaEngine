#pragma once
#include "EditorProject.hpp"
#include "ProjectTreeModel.hpp"

#include "ContextMenu.hpp"
#include "ScrollBar.hpp"
#include "TextInput.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace Editor {
class FileTree {
    using Path = ProjectTreeModel::Path;
    using Row = ProjectTreeModel::Row;
    ProjectTreeModel model_;
    Box dropArea_{};
    int dropRows_{};
    Path released_;
    bool deferClick_{};
    Path selection_;
    Path anchor_;
    std::vector<Path> selected_;
    enum class Action { None, NewFile, NewFolder, Cut, Copy, Paste, Delete };
    enum class Transfer { None, Cut, Copy };
    using Menu = ContextMenu<Action>;
    Menu menu_;
    static constexpr Menu::Item folderActions_[]{
        {"New File", {}, Action::NewFile},
        {"New Folder", {}, Action::NewFolder},
        {"Paste", {}, Action::Paste}
    };
    static constexpr Menu::Item fileActions_[]{
        {"New File", {}, Action::NewFile},
        {"New Folder", {}, Action::NewFolder},
        {"Cut", {}, Action::Cut},
        {"Copy", {}, Action::Copy},
        {"Paste", {}, Action::Paste},
        {"Delete", {}, Action::Delete}
    };
    Path destination_;
    std::vector<Path> transfer_, pendingDelete_, dragSources_;
    Path dragSource_;
    Transfer transferMode_{};
    Action creating_{};
    CodeDocument name_;
    int nameLeft_{};
    int first_{}, left_{}, longest_{};
    ScrollBar horizontal_, vertical_;
    bool reveal_{};
    bool dragging_{};
    bool contextEntry_{}, pendingDeleteFolder_{};
    float dragX_{}, dragY_{};

    static bool contains(const Path& parent, const Path& path) {
        auto relative = path.lexically_relative(parent);
        return !relative.empty() && *relative.begin() != "..";
    }

    bool selected(const Path& path) const {
        return std::ranges::find(selected_, path) != selected_.end();
    }

    std::vector<Path> operationSelection() const {
        std::vector<Path> result;
        const auto& rows = model_.rows();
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

    Status create() {
        Path created;
        if (auto status = model_.create(destination_, name_.text, creating_ == Action::NewFolder, created); !status)
            return status;
        select(created, model_.rows(), false, false);
        reveal_ = true;
        cancel();
        return {};
    }

    bool moveEntries(const std::vector<Path>& sources, const Path& destination, auto&& modified,
                     auto&& report, auto&& moved) {
        if (!canMoveEntries(sources, destination, modified)) {
            report(fail("One or more selected entries cannot be moved there"));
            return false;
        }
        struct Moved { Path source, target; };
        std::vector<Moved> completed;
        auto rollback = [&]() {
            std::string errors;
            for (auto it = completed.rbegin(); it != completed.rend(); ++it) {
                Path restored;
                if (auto status = model_.move(it->target, it->source.parent_path(), restored); !status) {
                    if (!errors.empty()) errors += " / ";
                    errors += status.error();
                } else if (auto status = moved(it->target, restored); !status) {
                    if (!errors.empty()) errors += " / ";
                    errors += status.error();
                }
            }
            return errors;
        };
        for (const auto& source : sources) {
            Path target;
            if (auto status = model_.move(source, destination, target); !status) {
                const auto errors = rollback();
                report(fail(errors.empty() ? status.error() : status.error() + " / Rollback failed: " + errors));
                return false;
            }
            if (auto status = moved(source, target); !status) {
                completed.push_back({source, target});
                const auto errors = rollback();
                report(fail(errors.empty() ? status.error() : status.error() + " / Rollback failed: " + errors));
                return false;
            }
            completed.push_back({source, target});
        }
        selected_.clear();
        for (auto& entry : completed) selected_.push_back(entry.target);
        selection_ = completed.empty() ? Path{} : completed.back().target;
        anchor_ = selection_;
        model_.expand(destination);
        reveal_ = true;
        return true;
    }

    void copyEntries(const std::vector<Path>& sources, const Path& destination, auto&& modified, auto&& report) {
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
        selected_ = copied;
        selection_ = copied.empty() ? Path{} : copied.back();
        anchor_ = selection_;
        model_.expand(destination);
        reveal_ = true;
    }

    void paste(const Path& destination, auto&& modified, auto&& protectedEntry, auto&& report, auto&& moved) {
        if (transferMode_ == Transfer::Cut) {
            if (moveEntries(transfer_, destination, protectedEntry, report, moved)) {
                transfer_.clear();
                transferMode_ = Transfer::None;
            }
        }
        else if (transferMode_ == Transfer::Copy)
            copyEntries(transfer_, destination, modified, report);
    }

  public:
    explicit FileTree(Path root = Editor::project.root) : model_(std::move(root)) {}
    bool active{};
    void beginFrame() {
        dropArea_ = {};
        released_.clear();
    }
    const Path& released() const { return released_; }
    bool accepts(float x, float y) const { return dropArea_.contains(x, y); }
    Status importFile(const Path& source, float x, float y) {
        if (!accepts(x, y)) return fail("Drop outside the file tree");
        const int index = int(y - dropArea_.y) / 21;
        const auto& rows = model_.rows();
        auto destination = model_.root();
        if (index < dropRows_ && first_ + index < int(rows.size())) {
            const auto& row = rows[first_ + index];
            destination = row.folder ? row.path : row.path.parent_path();
        }
        Path target;
        if (auto status = model_.importFile(source, destination, target); !status) return status;
        model_.expand(destination);
        select(target, rows, false, false);
        reveal_ = true;
        return {};
    }
    void refresh() { model_.refresh(); }
    bool capturing() const { return menu_.active() || !pendingDelete_.empty() || dragging_; }
    bool naming() const { return creating_ == Action::NewFile || creating_ == Action::NewFolder; }
    void cancel() {
        menu_.close();
        creating_ = Action::None;
        pendingDelete_.clear();
        pendingDeleteFolder_ = false;
        dragSource_.clear();
        dragSources_.clear();
        dragging_ = deferClick_ = false;
    }
    void input(std::span<const TextInput::Input> events, Alpha::Engine::Window* window, auto&& report) {
        for (const auto& event : events) {
            if (!event.text.empty()) TextInput::insert(name_, event.text, true);
            else if (event.key.scancode == Alpha::Engine::Key::Escape) {
                cancel();
                return;
            } else if (event.key.scancode == Alpha::Engine::Key::Enter || event.key.scancode == Alpha::Engine::Key::NumpadEnter) {
                report(create());
                return;
            } else if (auto status = TextInput::edit(name_, event.key, window, true); !status) {
                report(std::move(status));
                return;
            }
        }
    }
    void draw(Surface& ui, int width, int top, Alpha::Engine::Window* window,
              auto&& modified, auto&& locked, auto&& open, auto&& report, auto&& moved,
              auto&& removed) {
        auto protectedEntry = [&](const Path& path) { return modified(path) || locked(path); };
        if (naming()) {
            ui.text({5, top, width - 10, 22}, creating_ == Action::NewFile ? "New File" : "New Folder");
            TextInput::field(ui, {5, top + 23, width - 10, 24}, name_, nameLeft_, true, "Name");
            if (ui.button({5, top + 51, 66, 23}, "Create")) report(create());
            else if (ui.button({75, top + 51, 66, 23}, "Cancel")) cancel();
            return;
        }
        if (!pendingDelete_.empty()) {
            ui.fill({4, top, width - 8, 70}, 0x292b2f);
            const auto prompt = pendingDelete_.size() > 1
                                    ? "Delete " + std::to_string(pendingDelete_.size()) + " selected entries" +
                                          (pendingDeleteFolder_ ? " and contents?" : "?")
                                    : pendingDeleteFolder_
                                          ? "Delete " + pendingDelete_.front().filename().string() + " and contents?"
                                          : "Delete " + pendingDelete_.front().filename().string() + "?";
            ui.text({10, top + 2, width - 20, 25}, prompt, 0xe0e0e0);
            int buttonWidth = std::max(48, (width - 22) / 2);
            if (ui.button({6, top + 36, buttonWidth, 24}, "Delete")) {
                auto paths = std::exchange(pendingDelete_, {});
                pendingDeleteFolder_ = false;
                if (!actionable(paths, protectedEntry)) {
                    report(fail("Save or close documents using selected entries before deleting them"));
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
                        std::erase_if(selected_, [&](const Path& item) { return contains(path, item); });
                        std::erase_if(transfer_, [&](const Path& item) { return contains(path, item); });
                        if (auto status = removed(path); !status) {
                            report(std::move(status));
                            break;
                        }
                    }
                    if (selected_.empty()) {
                        selection_.clear();
                        anchor_.clear();
                    } else if (!selected(selection_)) {
                        selection_ = selected_.back();
                    }
                    if (transfer_.empty())
                        transferMode_ = Transfer::None;
                }
            } else if (ui.button({12 + buttonWidth, top + 36, buttonWidth, 24}, "Cancel"))
                pendingDelete_.clear();
            if (pendingDelete_.empty())
                pendingDeleteFolder_ = false;
            return;
        }
        if (model_.update()) {
            longest_ = 0;
            for (const auto& row : model_.rows())
                longest_ = std::max(longest_, std::min(row.depth * 14, 90) + 40 + int(row.name.size()) * 9);
        }
        const int bottom = ui.height - 51;
        Box area{0, top, width, bottom - top};
        const bool context = (ui.gestures.pressed & Editor::RightButton) && ui.hover(area);
        if (context) {
            destination_ = model_.root();
            contextEntry_ = false;
            menu_.open(int(ui.mouse.x), int(ui.mouse.y));
            dragSource_.clear();
            dragging_ = deferClick_ = false;
        }
        const auto& rows = model_.rows();
        const int total = int(rows.size());
        const int columns = (longest_ + 8) / 9;
        auto visibleRows = [&](int available) {
            int bar = columns > available / 9 ? ScrollBar::thickness : 0;
            return std::max(1, (area.h - bar) / 21);
        };
        int listWidth = width - (total > visibleRows(width) ? ScrollBar::thickness : 0);
        const int count = visibleRows(listWidth);
        if (std::exchange(reveal_, false)) {
            auto row = std::ranges::find(rows, selection_, &Row::path);
            if (row != rows.end()) {
                int index = int(row - rows.begin());
                first_ = std::clamp(first_, std::max(0, index - count + 1), index);
            }
        }
        if (!ui.gestures.shift) first_ += ui.scroll(area);
        horizontal_.horizontal(ui, {0, top, listWidth, area.h}, std::max(1, listWidth / 9), columns, left_);
        vertical_.vertical(ui, {0, top, width, count * 21}, count, total, first_);
        if (!menu_.active()) {
            dropArea_ = ui.absolute({0, top, listWidth, area.h});
            dropRows_ = count;
        }
        if (!ui.mouse.down && !ui.mouse.released) {
            dragSource_.clear();
            dragSources_.clear();
            dragging_ = deferClick_ = false;
        }
        if (!menu_.active() && dragSource_.empty() && (ui.gestures.pressed & Editor::LeftButton)) {
            for (int i = first_; i < std::min(int(rows.size()), first_ + count); ++i) {
                const auto& row = rows[i];
                Box box{3, top + 21 * (i - first_), listWidth - 6, 21};
                if (ui.hover(box) && !row.link) {
                    dragSource_ = row.path;
                    deferClick_ = !ui.gestures.control && !ui.gestures.shift && !ui.gestures.twice &&
                                  (row.folder || (selected_.size() > 1 && selected(row.path)));
                    dragX_ = ui.mouse.x;
                    dragY_ = ui.mouse.y;
                    break;
                }
            }
        }
        if (!dragSource_.empty() && !dragging_ && (ui.mouse.down || ui.mouse.released) &&
            (std::abs(ui.mouse.x - dragX_) > 4 || std::abs(ui.mouse.y - dragY_) > 4)) {
            dragging_ = true;
            dragSources_ = selected(dragSource_) ? operationSelection() : std::vector<Path>{dragSource_};
        }
        Path dropDestination;
        bool dropTarget{};
        for (int i = first_; i < std::min(int(rows.size()), first_ + count); ++i) {
            const auto& row = rows[i];
            Box box{3, top + 21 * (i - first_), listWidth - 6, 21};
            bool hovered = ui.hover(box);
            if (selected(row.path) || hovered)
                ui.fill(box, selected(row.path) ? 0x325c87 : 0x444444);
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
            auto color = transferMode_ == Transfer::Cut &&
                                 std::ranges::find(transfer_, row.path) != transfer_.end()
                             ? 0x888888
                         : row.link                                               ? 0x999999
                         : row.folder                                             ? 0xe9c988
                                                                                  : 0xdddddd;
            ui.text({std::max(0,label), box.y, listWidth - std::max(0,label) - 7, 21},
                    modified(row.path) ? std::string(name) + " *" : name, color);
            if (context && ui.hover(box)) {
                if (!selected(row.path))
                    select(row.path, rows, false, false);
                destination_ = row.folder ? row.path : row.path.parent_path();
                contextEntry_ = !row.link;
            }
            const bool clicked = deferClick_ ? ui.mouse.released && !dragging_ && hovered && dragSource_ == row.path
                                               : ui.click(box);
            const bool doubleClick = ui.gestures.twice && ui.hover(box);
            if (!menu_.active() && (clicked || doubleClick)) {
                select(row.path, rows, ui.gestures.control, ui.gestures.shift);
                if (row.folder) {
                    if (!doubleClick && !ui.gestures.control && !ui.gestures.shift) {
                        model_.toggle(row.path);
                        if (!row.expanded && i - first_ >= count - 2)
                            first_ = i;
                    }
                } else if (!row.link && doubleClick)
                    open(row.path);
            }
            if (dragging_ && hovered) {
                dropDestination = row.folder ? row.path : row.path.parent_path();
                dropTarget = true;
                const bool valid = canMoveEntries(dragSources_, dropDestination, protectedEntry);
                ui.outline(box, valid ? 0x7ac2fe : 0xdc7769);
            }
        }
        if (menu_.active()) {
            if (contextEntry_) {
                auto items = std::to_array(fileActions_);
                const auto entries = operationSelection();
                const bool allowed = actionable(entries, modified) && std::ranges::all_of(entries, [&](const Path& path) {
                    auto row = std::ranges::find(rows, path, &Row::path);
                    return row != rows.end() && !row->link;
                });
                items[2].enabled = allowed && std::ranges::none_of(entries, locked);
                items[3].enabled = allowed;
                items[4].enabled = transferMode_ == Transfer::Cut
                                       ? canMoveEntries(transfer_, destination_, protectedEntry)
                                       : transferMode_ == Transfer::Copy &&
                                             canCopyEntries(transfer_, destination_, modified);
                items[5].enabled = items[2].enabled;
                auto action = menu_.draw(ui, area, items);
                if (action == Action::NewFile || action == Action::NewFolder)
                    creating_ = action;
                else if (action == Action::Cut) {
                    transfer_ = entries;
                    transferMode_ = Transfer::Cut;
                } else if (action == Action::Copy) {
                    transfer_ = entries;
                    transferMode_ = Transfer::Copy;
                }
                else if (action == Action::Paste)
                    paste(destination_, modified, protectedEntry, report, moved);
                else if (action == Action::Delete) {
                    pendingDelete_ = entries;
                    pendingDeleteFolder_ = std::ranges::any_of(entries, [&](const Path& path) {
                        auto row = std::ranges::find(rows, path, &Row::path);
                        return row != rows.end() && row->folder;
                    });
                }
            } else {
                auto items = std::to_array(folderActions_);
                items[2].enabled = transferMode_ == Transfer::Cut
                                       ? canMoveEntries(transfer_, destination_, protectedEntry)
                                       : transferMode_ == Transfer::Copy &&
                                             canCopyEntries(transfer_, destination_, modified);
                auto action = menu_.draw(ui, area, items);
                if (action == Action::NewFile || action == Action::NewFolder)
                    creating_ = action;
                else if (action == Action::Paste)
                    paste(destination_, modified, protectedEntry, report, moved);
            }
            if (naming()) {
                name_ = {};
                nameLeft_ = 0;
                model_.expand(destination_);
            }
            return;
        }
        if (dragging_) {
            if (!dropTarget && ui.hover(area)) {
                dropDestination = model_.root();
                dropTarget = true;
            }
            if (ui.mouse.released) {
                if (!dropTarget && dragSources_.size() == 1)
                    released_ = dragSources_.front();
                if (dropTarget && canMoveEntries(dragSources_, dropDestination, protectedEntry) &&
                    moveEntries(dragSources_, dropDestination, protectedEntry, report, moved) &&
                    transferMode_ == Transfer::Cut &&
                    std::ranges::any_of(dragSources_, [&](const Path& source) {
                        return std::ranges::any_of(transfer_, [&](const Path& item) {
                            return contains(source, item) || contains(item, source);
                        });
                    })) {
                    transfer_.clear();
                    transferMode_ = Transfer::None;
                }
                dragSource_.clear();
                dragSources_.clear();
                dragging_ = deferClick_ = false;
            }
        } else if (ui.mouse.released || !ui.mouse.down) {
            deferClick_ = false;
            dragSource_.clear();
            dragSources_.clear();
        }
        if (ui.button({4, bottom, 62, 23}, "Refresh"))
            refresh();
        if (ui.button({68, bottom, 48, 23}, "All", model_.all())) {
            model_.showAll(!model_.all());
            first_ = 0;
        }
        if (ui.button({118, bottom, width - 122, 23}, "Copy path", false, !selected_.empty())) {
            if (!window) report(fail("Clipboard unavailable"));
            else {
                std::string paths;
                for (const auto& path : selected_) {
                    if (!paths.empty()) paths += '\n';
                    paths += path.lexically_relative(model_.root()).generic_string();
                }
                if (auto status = window->setClipboardText(paths); !status)
                    report(std::move(status));
            }
        }
    }
    void drawDrag(Surface& ui, const Alpha::Engine::PointerState& pointer) const {
        if (!dragging_ || !pointer.down) return;
        auto label = dragSource_.filename().string();
        if (dragSources_.size() > 1)
            label += " +" + std::to_string(dragSources_.size() - 1);
        int glyphs = 0;
        for (unsigned char c : label)
            if ((c & 0xc0) != 0x80) ++glyphs;
        const int maxWidth = std::max(24, ui.width - 8);
        const int textWidth = maxWidth - 10;
        const float fontSize = glyphs
            ? std::min(14.f, textWidth * 14.f / (glyphs * 12.f))
            : 14.f;
        const int boxWidth = std::min(maxWidth, int(std::ceil(glyphs * 12.f * fontSize / 14.f)) + 10);
        int x = int(pointer.x) + 10;
        if (x + boxWidth > ui.width - 4) x = int(pointer.x) - boxWidth - 10;
        x = std::clamp(x, 4, std::max(4, ui.width - boxWidth - 4));
        int y = int(pointer.y) + 8;
        if (y + 24 > ui.height) y = int(pointer.y) - 32;
        y = std::clamp(y, 0, std::max(0, ui.height - 24));
        ui.fill({x, y, boxWidth, 24}, 0x325c87);
        ui.textWithFont({x + 5, y, boxWidth - 10, 24}, label, 0xd0d0d0, "", fontSize);
    }
};
}
