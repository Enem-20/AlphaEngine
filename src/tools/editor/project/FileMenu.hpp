#pragma once
#include "ContextMenu.hpp"
#include "ProjectTreeModel.hpp"
#include <array>

namespace Editor {
class FileMenu {
    using Path = ProjectTreeModel::Path;
    using Row = ProjectTreeModel::Row;
public:
    enum class Action { None, NewFile, NewFolder, Cut, Copy, Paste, Delete, Rename, Convert, Cpp, Lua, Json, CopyGuid, ImportSettings, Compare };
private:
    using Menu = ContextMenu<Action>;
    Menu menu_;
    bool formats_{};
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
        {"Convert UI", ">", Action::Convert},
        {"Copy GUID", {}, Action::CopyGuid},
        {"Version Control", ">", Action::Compare}
    };
public:
    bool active() const { return menu_.active(); }
    void close() { menu_.close(); }
    void open(int x, int y) {
        formats_ = false;
        menu_.open(x, y);
    }

    Action draw(Surface& ui, Box area, bool entry, const auto& rows, const auto& entries,
                bool allowed, bool movable, bool paste, bool guid, auto&& convert) {
        if (!entry) {
            auto folders = std::to_array(folderActions_);
            folders[2].enabled = paste;
            return menu_.draw(ui, area, folders);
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
        if (formats_) {
            auto formats = std::to_array(formatActions_);
            for (auto& format : formats)
                format.enabled = allowed && std::ranges::any_of(entries, [&](const Path& path) {
                    return path.extension() != format.shortcut;
                });
            auto action = menu_.draw(ui, area, formats);
            if (action != Action::None)
                convert(entries, action == Action::Cpp ? "cpp" : action == Action::Lua ? "lua" : "json");
            return Action::None;
        }
        items[8].enabled = allowed;
        size_t count = 8;
        if (convertible) ++count;
        if (guid) items[count++] = items[9];
        if (!entries.empty() && std::ranges::all_of(entries, [&](const Path& path) {
                auto row = std::ranges::find(rows, path, &Row::path);
                return row != rows.end() && !row->folder && !row->link;
            })) {
            if (int(count + 1) * 22 + 6 > area.h) {
                std::move_backward(items.begin(), items.begin() + count, items.begin() + count + 1);
                items[0] = fileActions_[10];
            } else items[count] = fileActions_[10];
            ++count;
        }
        auto action = menu_.draw(ui, area, std::span(items).first(count), 212, 18);
        if (action == Action::Convert) {
            formats_ = true;
            menu_.open(int(ui.mouse.x) - 8, int(ui.mouse.y));
            return Action::None;
        }
        return action;
    }
};
}
