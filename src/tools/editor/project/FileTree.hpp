#pragma once
#include "EditorProject.hpp"
#include <Alpha/Engine/SaveFile.hpp>
#include "FileOperations.hpp"
#include "ProjectAssets.hpp"
#include "FileSelection.hpp"
#include "ComponentPatch.hpp"

#include "FileMenu.hpp"
#include "vcs/AccessHint.hpp"
#include "DropdownButton.hpp"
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
    FileOperations::Check check_;
    Box dropArea_{};
    int dropRows_{};
    Path released_;
    bool deferClick_{};
    FileSelection selection;
    enum class Transfer { None, Cut, Copy };
    using Action = FileMenu::Action;
    FileMenu menu_;
    std::optional<Vcs::SaveCheckout> hoverAccess_;
    DropdownButton visibility_;
    Path destination_;
    std::vector<Path> transfer_, pendingDelete_, dragSources_, deleted_;
    Path dragSource_;
    Transfer transferMode_{};
    Action creating_{};
    Path renameSource_;
    bool submit_{};
    CodeDocument name_;
    int nameLeft_{};
    int first_{}, left_{}, longest_{};
    ScrollBar horizontal_, vertical_;
    bool reveal_{};
    bool browseOnly_{};
    bool dragging_{};
    bool contextEntry_{}, pendingDeleteFolder_{}, componentEntry_{};
    bool changed_{};
    float dragX_{}, dragY_{};

    Status create() {
        Path created;
        if (auto status = model_.create(destination_, name_.text, creating_ == Action::NewFolder, created); !status)
            return status;
        selection.select(created, model_.rows(), false, false);
        changed_ = true;
        reveal_ = true;
        cancel();
        return {};
    }

    Status rename(auto&& blocked, auto&& moved, auto&& component) {
        if (blocked(renameSource_)) return fail("Save or release the entry before renaming");
        Path target;
        if (componentEntry_) {
            auto leaf = ProjectTreeModel::entryName(name_.text);
            if (!leaf) return fail(leaf.error());
            if (!leaf->has_extension()) *leaf += renameSource_.extension();
            target = renameSource_.parent_path() / *leaf;
            if (auto status = component(renameSource_, target); !status) return status;
        } else if (auto status = operations().rename(renameSource_, name_.text, target, moved); !status) return status;
        transfer_.clear();
        transferMode_ = Transfer::None;
        selection.replace({target});
        reveal_ = true;
        cancel();
        return {};
    }

    FileOperations operations() { return FileOperations(model_, check_); }
    auto transferred(const Path& destination) {
        return [this, destination](std::vector<Path> paths) {
            selection.replace(std::move(paths));
            model_.expand(destination);
            reveal_ = true;
        };
    }

    void paste(const Path& destination, auto&& modified, auto&& protectedEntry, auto&& report, auto&& moved) {
        if (transferMode_ == Transfer::Cut) {
            if (operations().moveEntries(transfer_, destination, protectedEntry, report, moved, transferred(destination))) {
                transfer_.clear();
                transferMode_ = Transfer::None;
            }
        }
        else if (transferMode_ == Transfer::Copy)
            operations().copyEntries(transfer_, destination, modified, report, [&](auto paths) {
                changed_ = true;
                transferred(destination)(std::move(paths));
            });
    }

  public:
    explicit FileTree(Path root = Editor::project.root, FileOperations::Check check = {})
        : model_(std::move(root)), check_(std::move(check)) {}
    bool active{};
    void browseOnly(bool value) {
        if (value == browseOnly_) return;
        cancel();
        browseOnly_ = value;
    }
    void beginFrame() {
        visibility_.beginFrame();
        hoverAccess_.reset();
        dropArea_ = {};
        released_.clear();
    }
    void drawAccessHint(Surface& ui) const {
        if (hoverAccess_ && !capturing() && !ui.mouse.down) Vcs::AccessHint::tooltip(ui, *hoverAccess_);
    }
    bool filtering() const { return visibility_.active(); }
    void drawFilters(Surface& ui, Window* window) {
        if (int selected = visibility_.draw(ui, window); selected >= 0) {
            model_.showAll(selected != 0);
            first_ = 0;
        }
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
        changed_ = true;
        model_.expand(destination);
        selection.select(target, rows, false, false);
        reveal_ = true;
        return {};
    }
    void refresh() { model_.refresh(); }
    ProjectTreeModel& model() { return model_; }
    std::span<const Path> deleted() const { return deleted_; }
    void indexed() { deleted_.clear(); }
    void follow(FileMoves::Batch moves) {
        auto update = [&](Path& path) {
            if (!path.empty()) path = FileMoves::destination(moves, path);
        };
        update(selection.selection_);
        update(selection.anchor_);
        for (auto& path : selection.selected_) update(path);
        for (auto& path : transfer_) update(path);
        if (!selection.selection_.empty()) model_.expand(selection.selection_.parent_path());
        refresh();
        reveal_ = true;
    }
    void assetsChanged() { changed_ = true; refresh(); }
    bool takeChanges() { return std::exchange(changed_, false); }
    bool capturing() const { return menu_.active() || filtering() || !pendingDelete_.empty() || dragging_; }
    bool naming() const { return creating_ != Action::None; }
    void cancel() {
        menu_.close();
        visibility_.close();
        creating_ = Action::None;
        submit_ = false;
        renameSource_.clear();
        pendingDelete_.clear();
        pendingDeleteFolder_ = false;
        componentEntry_ = false;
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
                submit_ = true;
                return;
            } else if (auto status = TextInput::edit(name_, event.key, window, true); !status) {
                report(std::move(status));
                return;
            }
        }
    }
    void draw(Surface& ui, int width, int top, Alpha::Engine::Window* window,
              auto&& modified, auto&& locked, auto&& open, auto&& report, auto&& moved,
              auto&& removed, auto&& component) {
        auto protectedEntry = [&](const Path& path) { return modified(path) || locked(path); };
        if (naming()) {
            bool renaming = creating_ == Action::Rename;
            ui.text({5, top, width - 10, 22}, componentEntry_ ? "Rename component and references" :
                    renaming ? "Rename" : creating_ == Action::NewFile ? "New File" : "New Folder");
            TextInput::field(ui, {5, top + 23, width - 10, 24}, name_, nameLeft_, true, "Name");
            if (ui.button({5, top + 51, 66, 23}, renaming ? "Rename" : "Create") || std::exchange(submit_, false))
                report(renaming ? rename(protectedEntry, moved, component) : create());
            else if (ui.button({75, top + 51, 66, 23}, "Cancel")) cancel();
            return;
        }
        if (!pendingDelete_.empty()) {
            ui.fill({4, top, width - 8, 70}, Palette::surface);
            const auto prompt = componentEntry_ ? "Delete " + pendingDelete_.front().stem().string() + " and all instances?" :
                                pendingDelete_.size() > 1
                                    ? "Delete " + std::to_string(pendingDelete_.size()) + " selected entries" +
                                          (pendingDeleteFolder_ ? " and contents?" : "?")
                                    : pendingDeleteFolder_
                                          ? "Delete " + pendingDelete_.front().filename().string() + " and contents?"
                                          : "Delete " + pendingDelete_.front().filename().string() + "?";
            ui.text({10, top + 2, width - 20, 25}, prompt, Palette::text);
            int buttonWidth = std::max(48, (width - 22) / 2);
            if (ui.button({6, top + 36, buttonWidth, 24}, "Delete")) {
                auto paths = std::exchange(pendingDelete_, {});
                pendingDeleteFolder_ = false;
                if (std::exchange(componentEntry_, false)) {
                    auto status = component(paths.front(), Path{});
                    if (status) {
                        transfer_.clear();
                        transferMode_ = Transfer::None;
                        selection.replace({});
                    }
                    report(std::move(status));
                    return;
                }
                operations().remove(paths, protectedEntry, report, removed, [&](const Path& path) {
                    changed_ = true;
                    deleted_.push_back(path);
                    std::erase_if(selection.selected_, [&](const Path& item) { return FileSelection::contains(path, item); });
                    std::erase_if(transfer_, [&](const Path& item) { return FileSelection::contains(path, item); });
                });
                if (selection.selected_.empty()) {
                    selection.selection_.clear();
                    selection.anchor_.clear();
                } else if (!selection.selected(selection.selection_)) {
                    selection.selection_ = selection.selected_.back();
                }
                if (transfer_.empty())
                    transferMode_ = Transfer::None;
            } else if (ui.button({12 + buttonWidth, top + 36, buttonWidth, 24}, "Cancel"))
                pendingDelete_.clear();
            if (pendingDelete_.empty()) {
                pendingDeleteFolder_ = false;
                componentEntry_ = false;
            }
            return;
        }
        if (model_.update()) {
            longest_ = 0;
            for (const auto& row : model_.rows())
                longest_ = std::max(longest_, std::min(row.depth * 14, 90) + 40 + int(row.name.size()) * 9);
        }
        const int bottom = ui.height - 51;
        Box area{0, top, width, bottom - top};
        const bool context = !browseOnly_ && (ui.gestures.pressed & Editor::RightButton) && ui.hover(area);
        if (context) {
            destination_ = model_.root();
            contextEntry_ = false;
            const auto anchor = ui.absolute({int(ui.mouse.x), int(ui.mouse.y), 1, 1});
            menu_.open(anchor.x, anchor.y);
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
            auto row = std::ranges::find(rows, selection.selection_, &Row::path);
            if (row != rows.end()) {
                int index = int(row - rows.begin());
                first_ = std::clamp(first_, std::max(0, index - count + 1), index);
            }
        }
        if (!ui.gestures.shift && !menu_.active()) first_ += ui.scroll(area);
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
        if (!browseOnly_ && !menu_.active() && dragSource_.empty() && (ui.gestures.pressed & Editor::LeftButton)) {
            for (int i = first_; i < std::min(int(rows.size()), first_ + count); ++i) {
                const auto& row = rows[i];
                Box box{3, top + 21 * (i - first_), listWidth - 6, 21};
                if (ui.hover(box) && !row.link) {
                    dragSource_ = row.path;
                    deferClick_ = !ui.gestures.control && !ui.gestures.shift && !ui.gestures.twice &&
                                  (row.folder || (selection.selected_.size() > 1 && selection.selected(row.path)));
                    dragX_ = ui.mouse.x;
                    dragY_ = ui.mouse.y;
                    break;
                }
            }
        }
        if (!dragSource_.empty() && !dragging_ && (ui.mouse.down || ui.mouse.released) &&
            (std::abs(ui.mouse.x - dragX_) > 4 || std::abs(ui.mouse.y - dragY_) > 4)) {
            dragging_ = true;
            dragSources_ = selection.selected(dragSource_) ? selection.operationSelection(model_.rows()) : std::vector<Path>{dragSource_};
        }
        Path dropDestination;
        bool dropTarget{};
        const bool perforce = Editor::project.files().active();
        for (int i = first_; i < std::min(int(rows.size()), first_ + count); ++i) {
            const auto& row = rows[i];
            Box box{3, top + 21 * (i - first_), listWidth - 6, 21};
            bool hovered = ui.hover(box);
            if (selection.selected(row.path) || hovered)
                ui.fill(box, selection.selected(row.path) ? Palette::accent : Palette::hover);
            int x = 7 + std::min(row.depth * 14, 90) - left_ * 9;
            if (row.folder && x >= 0)
                ui.text({x, box.y, 15, 21}, row.expanded ? "-" : "+", Palette::warning);
            else if (perforce && !row.folder && !row.link && x >= 0 && x + 15 < listWidth) {
                auto access = Editor::project.files().access(row.path);
                Box icon{x, box.y, 15, 21};
                Vcs::AccessHint::icon(ui, icon, access);
                if (ui.hover(icon)) hoverAccess_ = std::move(access);
            }
            auto name = std::string_view(row.name);
            int label = x + 15;
            while (label < 0 && !name.empty()) {
                name.remove_prefix(1);
                while (!name.empty() && (name.front() & 0xc0) == 0x80) name.remove_prefix(1);
                label += 9;
            }
            auto color = transferMode_ == Transfer::Cut &&
                                 std::ranges::find(transfer_, row.path) != transfer_.end()
                             ? Palette::disabled
                         : row.link                                               ? Palette::muted
                         : row.folder                                             ? Palette::warning
                                                                                  : Palette::text;
            ui.text({std::max(0,label), box.y, listWidth - std::max(0,label) - 7, 21},
                    modified(row.path) ? std::string(name) + " *" : name, color);
            if (context && ui.hover(box)) {
                if (!selection.selected(row.path))
                    selection.select(row.path, rows, false, false);
                destination_ = row.folder ? row.path : row.path.parent_path();
                contextEntry_ = !row.link;
            }
            const bool clicked = deferClick_ ? ui.mouse.released && !dragging_ && hovered && dragSource_ == row.path
                                               : ui.click(box);
            const bool doubleClick = ui.gestures.twice && ui.hover(box);
            if (!menu_.active() && (clicked || doubleClick)) {
                selection.select(row.path, rows, ui.gestures.control, ui.gestures.shift);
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
                const bool valid = operations().canMoveEntries(dragSources_, dropDestination, protectedEntry);
                ui.outline(box, valid ? Palette::handle : Palette::error);
            }
        }
        if (menu_.active()) return;
        if (dragging_) {
            if (!dropTarget && ui.hover(area)) {
                dropDestination = model_.root();
                dropTarget = true;
            }
            if (ui.mouse.released) {
                if (!dropTarget && dragSources_.size() == 1)
                    released_ = dragSources_.front();
                if (dropTarget && operations().canMoveEntries(dragSources_, dropDestination, protectedEntry) &&
                    operations().moveEntries(dragSources_, dropDestination, protectedEntry, report, moved, transferred(dropDestination)) &&
                    transferMode_ == Transfer::Cut &&
                    std::ranges::any_of(dragSources_, [&](const Path& source) {
                        return std::ranges::any_of(transfer_, [&](const Path& item) {
                            return FileSelection::contains(source, item) || FileSelection::contains(item, source);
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
        static constexpr std::string_view modes[]{"Project files", "All files"};
        const int refreshWidth = width >= 214 ? 62 : 54;
        const int modeWidth = std::clamp(width - refreshWidth - 84, 73, 110);
        const int copyX = 8 + refreshWidth + modeWidth;
        if (ui.button({4, bottom, refreshWidth, 23}, "Refresh")) {
            refresh();
            changed_ = true;
        }
        visibility_.button(ui, {6 + refreshWidth, bottom, modeWidth, 23}, modes, model_.all(),
                           modeWidth >= 102 ? "" : model_.all() ? "All" : "Project");
        if (ui.button({copyX, bottom, width - copyX - 4, 23}, width - copyX >= 74 ? "Copy path" : "Copy",
                      false, !selection.selected_.empty())) {
            if (!window) report(fail("Clipboard unavailable"));
            else {
                std::string paths;
                for (const auto& path : selection.selected_) {
                    if (!paths.empty()) paths += '\n';
                    paths += path.lexically_relative(model_.root()).generic_string();
                }
                if (auto status = window->setClipboardText(paths); !status)
                    report(std::move(status));
            }
        }
    }
    bool menuActive() const { return menu_.active(); }
    void closeMenu() { menu_.close(); }

    // Render after all workspace panes, outside the project tree's clip.
    void drawMenu(Surface& ui, Alpha::Engine::Window* window, auto&& modified, auto&& locked,
                  auto&& open, auto&& report, auto&& moved, auto&& convert, auto&& versions) {
        if (!menu_.active()) return;
        const auto& rows = model_.rows();
        auto protectedEntry = [&](const Path& path) { return modified(path) || locked(path); };
        const auto entries = selection.operationSelection(rows);
        const bool allowed = operations().actionable(entries, modified) && std::ranges::all_of(entries, [&](const Path& path) {
            auto row = std::ranges::find(rows, path, &Row::path);
            return row != rows.end() && !row->link;
        });
        const bool movable = allowed && std::ranges::none_of(entries, locked);
        const bool canPaste = transferMode_ == Transfer::Cut
            ? operations().canMoveEntries(transfer_, destination_, protectedEntry)
            : transferMode_ == Transfer::Copy && operations().canCopyEntries(transfer_, destination_, modified);
        const bool guid = !entries.empty() && std::ranges::all_of(entries, [&](const Path& file) {
            auto it = std::ranges::find(rows, file, &Row::path);
            return it != rows.end() && !it->link && !it->folder &&
                   AssetRegistry::managed(file.lexically_relative(model_.root()));
        });
        const bool draft = entries.size() == 1 && Editor::project.files().drafted(entries.front());
        auto command = menu_.draw(ui, window, contextEntry_, rows, entries, allowed, movable, canPaste, guid, draft);
        if (command.revision != Vcs::FileAction::None) return versions(entries, command.revision);
        auto action = command.local;
        if (action == Action::Cpp || action == Action::Lua || action == Action::Json)
            return convert(entries, action == Action::Cpp ? "cpp" : action == Action::Lua ? "lua" : "json");
        if (action == Action::ImportSettings) {
            const auto file = model_.root()/"import.settings.json";
            std::error_code ec;
            if (std::filesystem::is_symlink(file,ec))
                return report(fail("Import settings must be a local project file"));
            if (!std::filesystem::exists(file,ec)) {
                constexpr auto defaults = R"({
  "default": {
    "includeModels": true,
    "generateLods": true,
    "modelScale": 1,
    "flipV": false,
    "textures": true,
    "materials": true,
    "animationFps": 0,
    "maxVertices": 262144,
    "maxBones": 256,
    "influences": 4
  },
  "linux": {},
  "windows": {},
  "ps1": {}
}
)";
                if (auto result=createDocumentFile(file,defaults); !result) return report(std::move(result));
                changed_ = true;
                model_.refresh();
            }
            selection.replace({file});
            reveal_ = true;
            open(file);
            return;
        }
        if (action == Action::CopyGuid) {
            if (!window) return report(fail("Clipboard unavailable"));
            AssetRegistry registry;
            if (auto status = registry.open(model_.root()); !status)
                return report(std::move(status));
            std::string ids;
            for (const auto& file : entries) {
                auto id = registry.id(file);
                if (id.empty()) {
                    assetsChanged();
                    return report(fail("Refreshing asset index. Copy GUID again after refresh."));
                }
                if (!ids.empty()) ids += '\n';
                ids += id;
            }
            return report(window->setClipboardText(ids));
        }
        if (action == Action::Rename || action == Action::Delete) {
            auto found = std::ranges::find_if(entries, [&](const auto& file) {
                return ComponentPatch::standalone(model_.root(), file);
            });
            if (found != entries.end() && std::ranges::any_of(entries, [&](const auto& file) {
                    return !ComponentPatch::candidate(model_.root(), file) || file.stem() != found->stem();
                })) {
                report(fail("Change one component at a time"));
                return;
            }
            componentEntry_ = found != entries.end();
        }
        if (action == Action::NewFile || action == Action::NewFolder || action == Action::Rename)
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
        if (naming()) {
            name_ = {};
            nameLeft_ = 0;
            if (creating_ == Action::Rename) {
                renameSource_ = entries.front();
                auto filename = renameSource_.filename().u8string();
                name_.text.assign(reinterpret_cast<const char*>(filename.data()), filename.size());
                auto row = std::ranges::find(rows, renameSource_, &Row::path);
                name_.cursor = row != rows.end() && row->folder ? filename.size() : renameSource_.stem().u8string().size();
            } else
                model_.expand(destination_);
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
        ui.fill({x, y, boxWidth, 24}, Palette::accent);
        ui.textWithFont({x + 5, y, boxWidth - 10, 24}, label, Palette::text, "", fontSize);
    }
};
}
