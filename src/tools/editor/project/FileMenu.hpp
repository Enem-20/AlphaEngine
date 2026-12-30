#pragma once
#include "ContextMenu.hpp"
#include "ProjectTreeModel.hpp"
#include "vcs/RevisionMenu.hpp"
#include <array>

namespace Editor {
class FileMenu {
    using Path = ProjectTreeModel::Path;
    using Row = ProjectTreeModel::Row;
public:
    enum class Action { None, NewFile, NewFolder, Cut, Copy, Paste, Delete, Rename, Cpp, Lua, Json, CopyGuid, ImportSettings };
private:
    using Command = Vcs::ContextCommand<Action>;
    using Menu = ContextMenu<Command>;
    Menu menu_;
    static constexpr Menu::Item formatActions_[]{
        {"C++", ".hpp", Action::Cpp},
        {"Lua", ".lua", Action::Lua},
        {"JSON", ".json", Action::Json}
    };
    static constexpr Menu::Item folderActions_[]{
        {"New File", {}, Action::NewFile},
        {"New Folder", {}, Action::NewFolder},
        {"Paste", {}, Action::Paste},
        {"Import Settings", {}, Action::ImportSettings}
    };
    static constexpr Menu::Item fileActions_[]{
        {"New File", {}, Action::NewFile},
        {"New Folder", {}, Action::NewFolder},
        {"Cut", {}, Action::Cut},
        {"Copy", {}, Action::Copy},
        {"Paste", {}, Action::Paste},
        {"Delete", {}, Action::Delete},
        {"Rename", {}, Action::Rename},
        {"Import Settings", {}, Action::ImportSettings},
        {"Convert UI", {}, {}},
        {"Copy GUID", {}, Action::CopyGuid},
        {"Version Control", {}, {}}
    };
public:
    bool active() const { return menu_.active(); }
    void close() { menu_.close(); }
    void open(int x, int y) {
        menu_.open(x, y);
    }

    Command draw(Surface& ui, const Window* window, bool entry, const auto& rows, const auto& entries,
                 bool allowed, bool movable, bool paste, bool guid, bool draft) {
        if (!entry) {
            auto folders = std::to_array(folderActions_);
            folders[2].enabled = paste;
            return menu_.draw(ui, window, folders);
        }
        auto items = std::to_array(fileActions_);
        items[2].enabled = items[5].enabled = movable;
        items[3].enabled = allowed;
        items[4].enabled = paste;
        items[6].enabled = movable && entries.size() == 1;
        const bool convertible = std::ranges::all_of(entries, [&](const Path& path) {
            auto row = std::ranges::find(rows, path, &Row::path);
            auto ext = path.extension();
            return row != rows.end() && (row->folder || ext == ".json" || ext == ".lua" ||
                   ext == ".hpp" || ext == ".h" || ext == ".inc" || ext == ".cpp");
        });
        auto formats = std::to_array(formatActions_);
        size_t count = 8;
        if (convertible) {
            for (auto& format : formats)
                format.enabled = allowed && std::ranges::any_of(entries, [&](const Path& path) {
                    return path.extension() != format.shortcut;
                });
            items[count].enabled = allowed;
            items[count].children = formats;
            items[count++].childWidth = 160;
        }
        if (guid) items[count++] = items[9];
        const Vcs::RevisionMenu::Options options{.single = entries.size() == 1, .draft = draft};
        const auto commands = Vcs::RevisionMenu::commands<Command>(options);
        if (!entries.empty() && std::ranges::all_of(entries, [&](const Path& path) {
                auto row = std::ranges::find(rows, path, &Row::path);
                return row != rows.end() && !row->folder && !row->link;
            })) {
            items[count] = fileActions_[10];
            items[count].childWidth = 270;
            items[count++].children = options.visible(commands);
        }
        return menu_.draw(ui, window, std::span(items).first(count), 212);
    }
};
}
