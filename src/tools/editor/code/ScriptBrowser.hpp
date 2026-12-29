#pragma once
#include "ScrollBar.hpp"
#include "EditorProject.hpp"
#include <Alpha/Engine/SaveFile.hpp>
namespace Editor {
class ScriptBrowser {
    using Path = std::filesystem::path;
    ScrollBar scriptsBar_;
    int page_{};
    std::vector<Path> files_;
    unsigned revision_{};
    Path root_{Editor::project.root};

  public:
    unsigned revision() const { return revision_; }
    const auto& files() {
        if (files_.empty()) refresh();
        return files_;
    }
    void reveal(const Path& file) {
        auto found = std::ranges::find(files_, file);
        if (found != files_.end()) page_ = int(found - files_.begin());
    }
    void refresh() {
        files_.clear();
        for (auto dir : {"src", "assets", "editor"}) {
            std::error_code ec;
            for (std::filesystem::recursive_directory_iterator i(root_ / dir, ec), end; !ec && i != end;
                 i.increment(ec)) {
                if (i->is_symlink(ec) || !i->is_regular_file(ec)) continue;
                auto ext = i->path().extension();
                if (ext == ".lua" || ext == ".slang" || ext == ".slangh" || ext == ".cpp" || ext == ".hpp" ||
                    ext == ".h" || ext == ".json" || ext == ".mat")
                    files_.push_back(i->path());
            }
        }
        for (auto name : {"limits.json", "settings.json"}) {
            std::error_code ec;
            auto path = root_ / name;
            if (std::filesystem::is_regular_file(std::filesystem::symlink_status(path, ec)))
                files_.push_back(path);
        }
        std::ranges::sort(files_);
        ++revision_;
    }
    void draw(Surface& ui, int width, int top, const Path& current, auto modified, auto open,
              std::string& info) {
        auto layout = root_ / "src/ui.lua";
        const Box hud{width - 62, ui.height - 48, 56, 22};
        if (ui.button(hud, "+ HUD")) {
            std::error_code ec;
            if (!std::filesystem::exists(layout, ec) && !ec) {
                auto result = createDocumentFile(
                    layout, "ui:mount(Canvas{\n    referenceWidth=320,\n    referenceHeight=240,\n    "
                            "Label{x=12, y=12, text=\"Hello\"}\n})\n");
                if (!result) {
                    info = result.error();
                    return;
                }
            }
            refresh();
            open(layout);
        }
        int rows = std::max(1, (ui.height - top - 82) / 22);
        if (ui.click(hud)) page_ = int(std::ranges::find(files_, layout) - files_.begin()) - rows + 1;
        page_ += ui.scroll({0, top, width, ui.height - top - 23});
        scriptsBar_.vertical(ui, {0, top + 30, width, rows * 22}, rows, int(files_.size()), page_);
        int listWidth = width - (int(files_.size()) > rows ? ScrollBar::thickness : 0);
        for (int i = page_; i < std::min(int(files_.size()), page_ + rows); ++i) {
            Box row{4, top + 30 + (i - page_) * 22, listWidth - 8, 22};
            bool selected = files_[i] == current;
            if (selected || ui.hover(row)) ui.fill(row, selected ? Palette::accent : Palette::hover);
            ui.text({10, row.y, listWidth - 16, 22},
                    files_[i].lexically_relative(root_).generic_string() + (modified(files_[i]) ? " *" : ""));
            if (ui.click(row)) open(files_[i]);
        }
        if (ui.button({5, ui.height - 48, 64, 22}, "Refresh")) refresh();
        if (int(files_.size()) > rows) {
            const int page = std::min(49, (width - 135) / 2);
            if (ui.button({72, ui.height - 48, page - 3, 22}, page < 44 ? "<" : "Prev")) page_ -= rows;
            if (ui.button({72 + page, ui.height - 48, page - 3, 22}, page < 44 ? ">" : "Next")) page_ += rows;
        }
    }
};
}
