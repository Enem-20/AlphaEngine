#pragma once
#include "EditorProject.hpp"

#include "PlatformExport.hpp"
#include "PlatformTree.hpp"
#include "BuildResults.hpp"
#include "CleanBuildPanel.hpp"
#include "DropdownButton.hpp"
#include "TextInput.hpp"

namespace Editor {
class PlatformPanel {
    PlatformProfiles model_;
    PlatformTree tree_;
    DropdownButton modeMenu_;
    std::string modeKey_;
    std::optional<GameBuildPlan> plan_;
    std::optional<CleanBuildPanel> cleaner_;
    BuildReport results_;
    bool showingResults_{}, build_{};
    std::filesystem::path root_;
    std::string selected_, message_;
    CodeDocument name_;
    bool saved_{}, dirty_{}, confirm_{}, error_{}, typing_{};
    int offset_{}, first_{}, left_{}, column_{};
    std::optional<PlatformComparison> comparison_;

    void notify(Status result, std::string success) {
        error_ = !result;
        message_ = result ? std::move(success) : result.error();
    }
    void changed() {
        confirm_ = false;
        dirty_ = true;
        error_ = false;
        message_.clear();
    }
    void compare(Surface &ui, Box box) {
        auto &rows = comparison_->rows;
        const int label = std::min(210, box.w / 3);
        const int cols = std::max(1, (box.w - label) / 190);
        const int width = (box.w - label) / cols;
        const int end = std::max(0, int(rows.front().size()) - 1 - cols);
        column_ = std::clamp(column_, 0, end);
        if (ui.button({box.x, box.y, 32, 24}, "<", false, column_ > 0))
            --column_;
        if (ui.button({box.x + 36, box.y, 32, 24}, ">", false, column_ < end))
            ++column_;
        ui.text({box.x + 80, box.y, box.w - 270, 24}, "Platform capabilities and selected modules", Palette::heading);
        if (ui.button({box.x + box.w - 154, box.y, 154, 24}, "Export CSV")) {
            auto directory = root_ / "build";
            std::error_code ec;
            std::filesystem::create_directories(directory, ec);
            notify(writeDocumentFile(directory / "platform-comparison.csv", comparison_->csv()),
                   "Saved build/platform-comparison.csv");
        }
        int capacity = std::max(1, (box.h - 70) / 30);
        offset_ = std::clamp(offset_ + ui.scroll(box), 0, std::max(0, int(rows.size()) - 1 - capacity));
        for (int i = 0; i <= capacity; ++i) {
            int row = i ? offset_ + i : 0;
            if (row >= int(rows.size()))
                break;
            int y = box.y + 36 + i * 30;
            ui.fill({box.x, y, box.w, 29}, !i ? Palette::selection : row % 2 ? Palette::surface : Palette::inset);
            ui.text({box.x + 10, y, label - 16, 29}, rows[row][0], Palette::secondary);
            for (int j = 0; j < cols && column_ + j + 1 < int(rows[row].size()); ++j) {
                auto &value = rows[row][column_ + j + 1];
                unsigned color = value == "Unavailable" || value == "OFF" ? Palette::muted : Palette::text;
                ui.text({box.x + label + j * width, y, width - 6, 29}, value, color);
            }
        }
    }
    void targets(Surface& ui, Box box, bool writable) {
        int size = 0;
        tree_.visit([&](const auto&) { ++size; });
        int capacity = std::max(1, box.h / 29);
        first_ = std::clamp(first_ + ui.scroll(box), 0, std::max(0, size - capacity));
        int index = -first_;
        tree_.visit([&](const PlatformTree::Row& row) {
            int i = index++;
            if (i < 0 || i >= capacity) return;
            int y = box.y + i * 29;
            int x = box.x + 6 + row.depth * 14;
            if (row.group() && ui.button({x, y, 20, 25}, tree_.folded(row) ? ">" : "v")) {
                tree_.fold(row);
                return;
            }
            x += 24;
            unsigned checked = row.checked(model_);
            bool enabled = !row.profiles.empty() && (row.group() || checked ||
                plan_->recipes.at(model_.profiles.at(row.id).base).error.empty());
            Box check{x + 2, y + 4, 17, 17};
            ui.fill(check, checked ? Palette::accent : Palette::inset);
            ui.outline(check, writable && enabled ? Palette::focus : Palette::divider);
            if (checked) ui.text(check, checked == row.profiles.size() ? "x" : "-", Palette::text, true);
            if (writable && enabled && ui.click({x, y, 22, 25})) {
                row.toggle(model_);
                changed();
            }
            Box label{x + 24, y, box.x + box.w - x - 30, 25};
            if (row.id == selected_) ui.fill(label, Palette::accent);
            else if (ui.hover(label)) ui.fill(label, Palette::section);
            ui.text({label.x + 5, y, label.w - 6, 25}, row.title, !enabled ? Palette::disabled :
                    row.group() ? Palette::heading : Palette::text);
            if (ui.click(label)) {
                if (row.group()) tree_.fold(row);
                else {
                    selected_ = row.id;
                    offset_ = 0;
                }
            }
        });
    }
    void settings(Surface &ui, Box box, bool writable) {
        int side = std::clamp(box.w / 3, 215, 316);
        ui.fill({box.x, box.y, side, box.h}, Palette::surface);
        ui.text({box.x + 10, box.y + 4, side - 16, 26}, "Build targets", Palette::heading);
        targets(ui, {box.x, box.y + 36, side, box.h - 184}, writable);
        auto &base = model_.profiles.at(selected_).base;
        auto &target = model_.target(selected_);
        int foot = box.y + box.h;
        ui.text({box.x + 10, foot - 147, side - 14, 24}, "Based on " + selected_, Palette::secondary);
        Box field{box.x + 7, foot - 118, side - 14, 26};
        if (ui.mouse.pressed)
            typing_ = ui.hover(field);
        typing_ = TextInput::field(ui, field, name_, left_, typing_, "new_id");
        if (ui.button({box.x + 7, foot - 86, side - 14, 26}, "+ Add profile", false, writable && !name_.text.empty())) {
            if (model_.clone(selected_, name_.text)) {
                selected_ = name_.text;
                changed();
                tree_.expand();
                tree_.rebuild(model_, *plan_);
                int i = 0;
                tree_.visit([&](const auto& row) {
                    if (row.id == selected_) first_ = std::max(0, i - (box.h - 184) / 29 + 1);
                    ++i;
                });
                message_ = "Profile copied. Check it to include it in Build Game.";
            } else
                notify(fail("Use a unique ID with a-z, 0-9 and _. Start with a letter."), {});
            return;
        }
        if (ui.button({box.x + 7, foot - 54, side - 14, 26}, "+ Create port", false, !name_.text.empty()))
            notify(PlatformPort::create(root_, model_, selected_, name_.text),
                   "Created platforms/" + name_.text + "/  -  SDK and backend required");
        ui.text({box.x + 10, foot - 26, side - 12, 24}, "Check targets to build", Palette::muted);
        int x = box.x + side + 20, w = box.w - side - 20;
        bool active = model_.active.at(base) == selected_;
        if (ui.button({x + w - 254, box.y, 142, 26}, active ? "CLI default" : "Set CLI default", active, writable && !active)) {
            model_.active[base] = selected_;
            changed();
        }
        if (ui.button({x + w - 104, box.y, 104, 26}, "Defaults", false, writable)) {
            model_.profiles.at(selected_).overrides.clear();
            changed();
        }
        ui.text({x, box.y, w - 260, 26}, selected_ + "   /   " + target.port.at("name"), Palette::text);
        int count = int(model_.labels.size() + target.facts.size()) + 2;
        int rows = std::max(1, (box.h - 36) / 30);
        offset_ = std::clamp(offset_ + ui.scroll({x, box.y, w, box.h}), 0, std::max(0, count - rows));
        int y = box.y + 36 - offset_ * 30;
        auto next = [&] {
            y += 30;
            return y >= box.y + 66 && y <= foot;
        };
        auto section = [&](const char *text) {
            if (!next())
                return;
            ui.fill({x, y - 30, w, 28}, Palette::section);
            ui.text({x + 10, y - 30, w - 16, 28}, text, Palette::heading);
        };
        section("Modules and features");
        static constexpr std::string_view modes[]{"Native", "Portable"};
        DropdownButton inactive;
        for (auto &[key, label] : model_.labels) {
            if (!next())
                continue;
            auto &option = target.options.at(key);
            const auto &mode = model_.mode(selected_, key);
            bool on = mode != "OFF", edit = writable && option.toggleable();
            Box hit{x + 6, y - 29, std::min(245, w / 2), 26};
            if (edit && ui.hover(hit))
                ui.fill(hit, Palette::section);
            Box check{x + 10, y - 24, 16, 16};
            ui.fill(check, edit && on ? Palette::accent : Palette::inset);
            ui.outline(check, edit ? Palette::focus : Palette::divider);
            if (on)
                ui.text(check, "x", edit ? Palette::text : Palette::disabled, true);
            ui.text({x + 36, y - 29, hit.w - 32, 26}, label, edit ? Palette::text : Palette::disabled);
            if (edit && ui.click(hit)) {
                model_.set(selected_, key, on ? "OFF" : option.enabled());
                changed();
                return;
            }
            int detail = x + hit.w + 10;
            if (option.accepts("PORTABLE")) {
                auto& menu = modeMenu_.active() && key != modeKey_ ? inactive : modeMenu_;
                menu.button(ui, {detail, y - 28, 100, 23}, modes, mode != "ON", {}, false,
                            writable && on && option.accepts("ON"));
                if (menu.active() && modeKey_ != key) modeKey_ = key;
                detail += 110;
            }
            ui.text({detail, y - 29, x + w - detail, 26}, option.reason, Palette::muted);
        }
        section("Platform capabilities");
        for (auto &[key, value] : target.facts) {
            if (!next())
                continue;
            ui.text({x + 10, y - 29, 172, 26}, key, Palette::secondary);
            ui.text({x + 186, y - 29, w - 190, 26}, value, Palette::text);
        }
    }

  public:
    Status open(const std::filesystem::path &root, const std::filesystem::path &build,
                const BuildReport& results = {}) {
        root_ = root;
        if (auto status = model_.open(root, build); !status)
            return status;
        auto project = Editor::project;
        project.root = root;
        plan_.emplace(project, model_);
        tree_.rebuild(model_, *plan_);
        results_ = results;
        showingResults_ = false;
        selected_ = *model_.builds.begin();
        return {};
    }
    bool buildRequested() const noexcept { return build_; }
    std::optional<BuildCleanup> takeCleanup() {
        if (cleaner_) return cleaner_->take();
        return {};
    }
    bool saved() const noexcept { return saved_; }
    bool typing() const noexcept { return typing_; }
    bool draw(Surface &ui, const auto &events, Window *window) {
        const bool choosing = modeMenu_.active();
        const auto mouse = ui.mouse;
        const auto scroll = ui.gestures.rows;
        modeMenu_.beginFrame();
        if (choosing) {
            ui.mouse = {};
            ui.gestures.rows = 0;
        }
        bool close = !choosing && window && window->isKeyPressed(Key::Escape);
        if (typing_ && !choosing)
            for (auto &e : events) {
                if (!e.text.empty())
                    TextInput::insert(name_, e.text, true);
                else if (auto status = TextInput::edit(name_, e.key, window, true); !status)
                    notify(std::move(status), {});
            }
        ui.fill({0, 0, ui.width, ui.height}, Palette::inset);
        int width = std::min(1180, ui.width - 32), x = (ui.width - width) / 2;
        if (cleaner_) {
            const auto action = cleaner_->draw(ui, x, width, close);
            if (action == CleanBuildPanel::Action::Back) cleaner_.reset();
            return action != CleanBuildPanel::Action::Clean;
        }
        const int startX = x + (width < 712 ? 106 : 156);
        const int tab = width < 712 ? 95 : 122;
        ui.text({x, 10, startX - x - 4, 30}, dirty_ ? "Platforms *" : "Platforms", Palette::text);
        if (ui.button({startX, 12, tab - 6, 26}, "Configure", !comparison_ && !showingResults_)) {
            comparison_.reset();
            showingResults_ = false;
            offset_ = 0;
        }
        if (ui.button({startX + tab, 12, tab - 6, 26}, "Compare", bool(comparison_))) {
            showingResults_ = false;
            comparison_.emplace(model_);
            typing_ = false;
            offset_ = column_ = 0;
        }
        if (ui.button({startX + 2 * tab, 12, tab - 6, 26}, "Results", showingResults_, !results_.empty())) {
            comparison_.reset();
            showingResults_ = true;
            typing_ = false;
            offset_ = 0;
        }
        const bool selected = !model_.builds.empty();
        const auto access = Editor::project.files().access(root_ / "game.platforms.json");
        const bool writable = access.editable();
        if (ui.button({x + width - 282, ui.height - 38, 92, 27}, "Clean...", false, !dirty_)) {
            auto project = Editor::project;
            project.root = root_;
            typing_ = false;
            if (auto status = cleaner_.emplace(project).open(root_, model_); !status) {
                cleaner_.reset();
                notify(std::move(status), {});
            }
            return true;
        }
        bool start = ui.button({x + width - 184, ui.height - 38, 184, 27},
            std::string(dirty_ ? "Apply & Build" : "Build Game") + " (" + std::to_string(model_.builds.size()) + ")",
            false, selected && (writable || !dirty_));
        if (ui.button({x + width - 198, 12, 88, 26}, "Apply", false, dirty_ && selected && writable) ||
            (start && dirty_)) {
            auto result = model_.save();
            if (result) {
                saved_ = true;
                dirty_ = confirm_ = false;
            }
            notify(std::move(result), "Saved game.platforms.json. Rebuild to apply.");
        }
        if (start && !dirty_) {
            build_ = true;
            return false;
        }
        if (ui.button({x + width - 104, 12, 104, 26}, confirm_ ? "Discard" : "Close"))
            close = true;
        if (close) {
            if (!dirty_ || confirm_)
                return false;
            confirm_ = true;
            message_ = "Unsaved profiles. Apply or discard changes.";
        }
        Box box{x, 54, width, ui.height - 100};
        if (width < 620 || box.h < 240)
            ui.text(box, "Enlarge the editor window", Palette::muted, true);
        else if (showingResults_)
            BuildResults::draw(ui, box, results_, offset_);
        else if (comparison_)
            compare(ui, box);
        else
            settings(ui, box, writable);
        auto& recipe = plan_->recipes.at(model_.profiles.at(selected_).base);
        auto hint = !selected ? std::string("Select at least one build target") :
                    showingResults_ ? "Linked RAM includes code and static data. Runtime peaks are separate." :
                    !recipe.error.empty() ? recipe.error : !recipe.bootstrap.empty() ?
                    "First build will prepare " + recipe.bootstrap : "Check targets to build. Select a name to configure it.";
        if (!writable && !comparison_ && !showingResults_)
            hint = "game.platforms.json   /   " + access.message;
        ui.text({x, ui.height - 38, width - 290, 30}, message_.empty() ? hint : message_,
                error_ ? Palette::error : Palette::secondary);
        if (choosing || modeMenu_.active()) {
            ui.mouse = mouse;
            ui.gestures.rows = scroll;
            if (!choosing) ui.mouse.pressed = false;
            const int selectedMode = modeMenu_.draw(ui, choosing ? window : nullptr);
            if (writable && selectedMode >= 0 && model_.set(selected_, modeKey_, selectedMode ? "PORTABLE" : "ON"))
                changed();
            ui.mouse.pressed = false;
        }
        return true;
    }
};
}
