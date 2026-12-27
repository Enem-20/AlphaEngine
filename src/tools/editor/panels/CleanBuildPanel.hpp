#pragma once

#include "BuildCleanup.hpp"
#include "GameBuildPlan.hpp"
#include "Surface.hpp"
#include <set>

namespace Editor {
class CleanBuildPanel {
    using Path = std::filesystem::path;
    BuildCleanup plan_;
    std::set<Path> selected_;
    int first_{};
    bool confirm_{};

  public:
    explicit CleanBuildPanel(const EditorProject& project) : plan_(project) {}
    Status open(const Path& root, const PlatformProfiles& profiles) {
        if (auto result = plan_.scan(); !result) return result;
        for (const auto& id : profiles.builds) {
            const auto dir = GameBuildPlan::directory(root, profiles, id);
            for (const auto& path : plan_.paths())
                if (!plan_.active(path) && (path == dir || path.filename() == id))
                    selected_.insert(path);
        }
        return {};
    }
    enum class Action { Back, Wait, Clean };
    Action draw(Surface& ui, int x, int width, bool escape) {
        if (escape || ui.button({x, 12, 90, 26}, "Back")) return Action::Back;
        ui.text({x + 104, 10, width - 104, 30}, "Clean builds", Palette::heading);
        if (ui.button({x, 54, 122, 26}, "Game builds")) {
            selected_.clear();
            for (auto& path : plan_.paths()) if (!plan_.active(path)) selected_.insert(path);
            confirm_ = false;
        }
        if (ui.button({x + 128, 54, 72, 26}, "All")) {
            selected_.insert(plan_.paths().begin(), plan_.paths().end());
            confirm_ = false;
        }
        if (ui.button({x + 206, 54, 72, 26}, "None")) {
            selected_.clear();
            confirm_ = false;
        }
        Box list{x, 92, width, ui.height - 210};
        const int rows = std::max(1, list.h / 30);
        const int count = int(plan_.paths().size());
        first_ = std::clamp(first_ + ui.scroll(list), 0, std::max(0, count - rows));
        if (!count) ui.text(list, "No project builds found", Palette::muted, true);
        for (int i = first_; i < std::min(first_ + rows, count); ++i) {
            const auto& path = plan_.paths()[i];
            Box row{x, list.y + 30 * (i - first_), width, 28};
            const bool checked = selected_.contains(path);
            ui.fill(row, ui.hover(row) ? Palette::section : Palette::surface);
            Box mark{x + 7, row.y + 5, 18, 18};
            ui.fill(mark, checked ? Palette::accent : Palette::inset);
            ui.outline(mark, Palette::divider);
            if (checked) ui.text(mark, "x", Palette::text, true);
            ui.text({x + 36, row.y, width - 200, 28}, plan_.label(path), Palette::text);
            if (plan_.active(path)) ui.text({x + width - 158, row.y, 158, 28}, "Active module", Palette::heading);
            if (ui.click(row)) {
                if (checked) selected_.erase(path);
                else selected_.insert(path);
                confirm_ = false;
            }
        }
        const bool exit = std::ranges::any_of(selected_, [&](const Path& path) { return plan_.active(path); });
        ui.text({x, ui.height - 109, width, 26}, "Deletes all files in checked folders except editor and dialogue layouts.", Palette::secondary);
        ui.text({x, ui.height - 82, width, 26}, exit ? "The active module requires saving changes and closing AlphaEditor." :
                "The next build starts from scratch. No build will start now.", Palette::heading);
        ui.text({x, ui.height - 40, width - 206, 28}, confirm_ ? "Delete the selected build outputs?" :
                std::to_string(selected_.size()) + " selected", Palette::text);
        if (ui.button({x + width - 200, ui.height - 40, 200, 28},
                      !confirm_ ? "Clean" : exit ? "Save, Clean & Exit" : "Confirm Clean", confirm_, !selected_.empty())) {
            if (confirm_) return Action::Clean;
            confirm_ = true;
        }
        return Action::Wait;
    }
    BuildCleanup take() {
        plan_.retain([&](const Path& path) { return selected_.contains(path); });
        return std::move(plan_);
    }
};
}
