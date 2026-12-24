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

namespace Editor {
class FileTree {
    using Path = ProjectTreeModel::Path;
    using Row = ProjectTreeModel::Row;
    ProjectTreeModel model_{Editor::project.root};
    Path selection_;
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
    Path transfer_, pendingDelete_, contextSelection_, dragSource_;
    Transfer transferMode_{};
    Action creating_{};
    CodeDocument name_;
    int nameLeft_{};
    int first_{}, left_{}, longest_{};
    ScrollBar horizontal_, vertical_;
    bool reveal_{};
    bool dragging_{};
    bool contextEntry_{}, contextFolder_{}, pendingDeleteFolder_{};
    float dragX_{}, dragY_{};

    static bool contains(const Path& parent, const Path& path) {
        auto relative = path.lexically_relative(parent);
        return !relative.empty() && *relative.begin() != "..";
    }

    Status create() {
        Path created;
        if (auto status = model_.create(destination_, name_.text, creating_ == Action::NewFolder, created); !status)
            return status;
        selection_ = std::move(created);
        reveal_ = true;
        cancel();
        return {};
    }

    void moveEntry(const Path& source, const Path& destination, auto&& modified, auto&& report, auto&& moved) {
        if (modified(source)) {
            report(fail("Save or close documents using this entry before moving it"));
            return;
        }
        Path target;
        if (auto status = model_.move(source, destination, target); !status) {
            report(std::move(status));
            return;
        }
        if (auto status = moved(source, target); !status) {
            Path restored;
            if (auto rollback = model_.move(target, source.parent_path(), restored); !rollback)
                report(fail("File moved, but the editor could not update its document: " +
                            status.error() + " / " + rollback.error()));
            else if (auto rollbackState = moved(target, restored); !rollbackState)
                report(fail("File restored, but the editor could not restore its document: " +
                            rollbackState.error()));
            else
                report(std::move(status));
            return;
        }
        if (transferMode_ == Transfer::Cut && transfer_ == source) {
            transfer_.clear();
            transferMode_ = Transfer::None;
        } else if (contains(source, transfer_)) {
            auto relative = transfer_.lexically_relative(source);
            transfer_ = relative == Path(".") ? target : target / relative;
        }
        selection_ = std::move(target);
        model_.expand(destination);
        reveal_ = true;
    }

    void copyEntry(const Path& source, const Path& destination, auto&& modified, auto&& report) {
        if (modified(source)) {
            report(fail("Save modified files before copying this entry"));
            return;
        }
        Path target;
        if (auto status = model_.copy(source, destination, target); !status) {
            report(std::move(status));
            return;
        }
        selection_ = std::move(target);
        model_.expand(destination);
        reveal_ = true;
    }

    void paste(const Path& destination, auto&& modified, auto&& report, auto&& moved) {
        if (transferMode_ == Transfer::Cut)
            moveEntry(transfer_, destination, modified, report, moved);
        else if (transferMode_ == Transfer::Copy)
            copyEntry(transfer_, destination, modified, report);
    }

  public:
    bool active{};
    void refresh() { model_.refresh(); }
    bool naming() const { return creating_ == Action::NewFile || creating_ == Action::NewFolder; }
    void cancel() {
        menu_.close();
        creating_ = Action::None;
        pendingDelete_.clear();
        pendingDeleteFolder_ = false;
        dragSource_.clear();
        dragging_ = false;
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
              auto&& modified, auto&& open, auto&& report, auto&& moved,
              auto&& removed) {
        if (naming()) {
            ui.text({5, top, width - 10, 22}, creating_ == Action::NewFile ? "New File" : "New Folder");
            TextInput::field(ui, {5, top + 23, width - 10, 24}, name_, nameLeft_, true, "Name");
            if (ui.button({5, top + 51, 66, 23}, "Create")) report(create());
            else if (ui.button({75, top + 51, 66, 23}, "Cancel")) cancel();
            return;
        }
        if (!pendingDelete_.empty()) {
            ui.fill({4, top, width - 8, 70}, 0x292b2f);
            ui.text({10, top + 2, width - 20, 25},
                    pendingDeleteFolder_
                        ? "Delete " + pendingDelete_.filename().string() + " and contents?"
                        : "Delete " + pendingDelete_.filename().string() + "?",
                    0xe0e0e0);
            int buttonWidth = std::max(48, (width - 22) / 2);
            if (ui.button({6, top + 36, buttonWidth, 24}, "Delete")) {
                auto path = std::exchange(pendingDelete_, {});
                pendingDeleteFolder_ = false;
                if (modified(path))
                    report(fail("Save or close documents using this entry before deleting it"));
                else if (auto status = model_.remove(path); !status)
                    report(std::move(status));
                else {
                    if (contains(path, selection_))
                        selection_.clear();
                    if (contains(path, transfer_)) {
                        transfer_.clear();
                        transferMode_ = Transfer::None;
                    }
                    if (auto status = removed(path); !status)
                        report(std::move(status));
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
            contextSelection_.clear();
            contextEntry_ = false;
            contextFolder_ = false;
            menu_.open(int(ui.mouse.x), int(ui.mouse.y));
            dragSource_.clear();
            dragging_ = false;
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
        if (!menu_.active() && dragSource_.empty() && (ui.gestures.pressed & Editor::LeftButton)) {
            for (int i = first_; i < std::min(int(rows.size()), first_ + count); ++i) {
                const auto& row = rows[i];
                Box box{3, top + 21 * (i - first_), listWidth - 6, 21};
                if (ui.hover(box) && !row.link) {
                    dragSource_ = row.path;
                    dragX_ = ui.mouse.x;
                    dragY_ = ui.mouse.y;
                    break;
                }
            }
        }
        if (!dragSource_.empty() && (ui.mouse.down || ui.mouse.released) &&
            (std::abs(ui.mouse.x - dragX_) > 4 || std::abs(ui.mouse.y - dragY_) > 4))
            dragging_ = true;
        Path dropDestination;
        bool dropTarget{};
        for (int i = first_; i < std::min(int(rows.size()), first_ + count); ++i) {
            const auto& row = rows[i];
            Box box{3, top + 21 * (i - first_), listWidth - 6, 21};
            bool hovered = ui.hover(box);
            if (row.path == selection_ || hovered)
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
            auto color = transferMode_ == Transfer::Cut && transfer_ == row.path ? 0x888888
                         : row.link                                               ? 0x999999
                         : row.folder                                             ? 0xe9c988
                                                                                  : 0xdddddd;
            ui.text({std::max(0,label), box.y, listWidth - std::max(0,label) - 7, 21},
                    modified(row.path) ? std::string(name) + " *" : name, color);
            if (context && ui.hover(box)) {
                selection_ = row.path;
                destination_ = row.folder ? row.path : row.path.parent_path();
                contextSelection_ = row.path;
                contextEntry_ = !row.link;
                contextFolder_ = row.folder;
            }
            const bool clicked = ui.click(box);
            const bool doubleClick = ui.gestures.twice && ui.hover(box);
            if (!menu_.active() && (clicked || doubleClick)) {
                selection_ = row.path;
                if (row.folder) {
                    if (!doubleClick) {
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
                const bool valid = model_.canMove(dragSource_, dropDestination);
                ui.outline(box, valid ? 0x7ac2fe : 0xdc7769);
            }
        }
        if (menu_.active()) {
            if (contextEntry_) {
                auto items = std::to_array(fileActions_);
                items[2].enabled = !modified(contextSelection_);
                items[3].enabled = !modified(contextSelection_);
                items[4].enabled = !transfer_.empty() && !modified(transfer_) &&
                                   (transferMode_ == Transfer::Cut ? model_.canMove(transfer_, destination_)
                                                                   : model_.canCopy(transfer_, destination_));
                items[5].enabled = !modified(contextSelection_);
                auto action = menu_.draw(ui, area, items);
                if (action == Action::NewFile || action == Action::NewFolder)
                    creating_ = action;
                else if (action == Action::Cut) {
                    transfer_ = contextSelection_;
                    transferMode_ = Transfer::Cut;
                } else if (action == Action::Copy) {
                    transfer_ = contextSelection_;
                    transferMode_ = Transfer::Copy;
                }
                else if (action == Action::Paste)
                    paste(destination_, modified, report, moved);
                else if (action == Action::Delete && !modified(contextSelection_)) {
                    pendingDelete_ = contextSelection_;
                    pendingDeleteFolder_ = contextFolder_;
                }
            } else {
                auto items = std::to_array(folderActions_);
                items[2].enabled = !transfer_.empty() && !modified(transfer_) &&
                                   (transferMode_ == Transfer::Cut ? model_.canMove(transfer_, destination_)
                                                                   : model_.canCopy(transfer_, destination_));
                auto action = menu_.draw(ui, area, items);
                if (action == Action::NewFile || action == Action::NewFolder)
                    creating_ = action;
                else if (action == Action::Paste)
                    paste(destination_, modified, report, moved);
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
                if (dropTarget && model_.canMove(dragSource_, dropDestination))
                    moveEntry(dragSource_, dropDestination, modified, report, moved);
                dragSource_.clear();
                dragging_ = false;
            }
        } else if (ui.mouse.released || !ui.mouse.down) {
            dragSource_.clear();
        }
        if (ui.button({4, bottom, 62, 23}, "Refresh"))
            refresh();
        if (ui.button({68, bottom, 48, 23}, "All", model_.all())) {
            model_.showAll(!model_.all());
            first_ = 0;
        }
        if (ui.button({118, bottom, width - 122, 23}, "Copy path", false, !selection_.empty())) {
            if (!window) report(fail("Clipboard unavailable"));
            else if (auto status = window->setClipboardText(
                         selection_.lexically_relative(model_.root()).generic_string()); !status)
                report(std::move(status));
        }
    }
    void drawDrag(Surface& ui, const Alpha::Engine::PointerState& pointer) const {
        if (!dragging_ || !pointer.down) return;
        const auto label = dragSource_.filename().string();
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
