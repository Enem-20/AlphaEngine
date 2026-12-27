#pragma once

#include "PlatformExport.hpp"
#include "TextInput.hpp"

namespace Editor {
class PlatformPanel {
    PlatformProfiles model_;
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
        ui.text({box.x + 80, box.y, box.w - 270, 24}, "Platform capabilities and selected modules", 0x9cc7ef);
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
            ui.fill({box.x, y, box.w, 29}, !i ? 0x284564 : row % 2 ? 0x2d2f32 : 0x25272a);
            ui.text({box.x + 10, y, label - 16, 29}, rows[row][0], 0xb5c7d8);
            for (int j = 0; j < cols && column_ + j + 1 < int(rows[row].size()); ++j) {
                auto &value = rows[row][column_ + j + 1];
                unsigned color = value == "Unavailable" || value == "OFF" ? 0x999999 : 0xe0e0e0;
                ui.text({box.x + label + j * width, y, width - 6, 29}, value, color);
            }
        }
    }
    void settings(Surface &ui, Box box) {
        int side = std::clamp(box.w / 5, 174, 254);
        ui.fill({box.x, box.y, side, box.h}, 0x27292c);
        ui.text({box.x + 10, box.y + 4, side - 16, 26}, "Profiles", 0x9cc7ef);
        auto &base = model_.profiles.at(selected_).base;
        auto &target = model_.target(selected_);
        int capacity = std::max(1, (box.h - 184) / 29);
        first_ = std::clamp(first_ + ui.scroll({box.x, box.y, side, box.h}), 0,
                            std::max(0, int(model_.profiles.size()) - capacity));
        int row = -first_;
        for (auto &[id, p] : model_.profiles) {
            int index = row++;
            if (index < 0 || index >= capacity)
                continue;
            auto title = (model_.active.at(p.base) == id ? "* " : "  ") + id;
            if (ui.button({box.x + 6, box.y + 36 + index * 29, side - 12, 26}, title, id == selected_)) {
                selected_ = id;
                offset_ = 0;
                return;
            }
        }
        int foot = box.y + box.h;
        ui.text({box.x + 10, foot - 147, side - 14, 24}, "Based on " + selected_, 0xb5c7d8);
        Box field{box.x + 7, foot - 118, side - 14, 26};
        if (ui.mouse.pressed)
            typing_ = ui.hover(field);
        typing_ = TextInput::field(ui, field, name_, left_, typing_, "new_id");
        if (ui.button({box.x + 7, foot - 86, side - 14, 26}, "+ Add profile", false, !name_.text.empty())) {
            if (model_.clone(selected_, name_.text)) {
                selected_ = name_.text;
                changed();
                first_ = std::max(0, int(std::distance(model_.profiles.begin(), model_.profiles.find(selected_))) -
                                         capacity + 1);
                message_ = "Profile copied. Choose Use for build to activate it.";
            } else
                notify(fail("Use a unique ID with a-z, 0-9 and _. Start with a letter."), {});
            return;
        }
        if (ui.button({box.x + 7, foot - 54, side - 14, 26}, "+ Create port", false, !name_.text.empty()))
            notify(PlatformPort::create(root_, model_, selected_, name_.text),
                   "Created platforms/" + name_.text + "/  -  SDK and backend required");
        ui.text({box.x + 10, foot - 26, side - 12, 24}, "*  Used for build", 0xaaaaaa);
        int x = box.x + side + 20, w = box.w - side - 20;
        bool active = model_.active.at(base) == selected_;
        if (ui.button({x + w - 254, box.y, 142, 26}, active ? "Used for build" : "Use for build", active, !active)) {
            model_.active[base] = selected_;
            changed();
        }
        if (ui.button({x + w - 104, box.y, 104, 26}, "Defaults")) {
            model_.profiles.at(selected_).overrides.clear();
            changed();
        }
        ui.text({x, box.y, w - 260, 26}, selected_ + "   /   " + target.port.at("name"), 0xe3e9ef);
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
            ui.fill({x, y - 30, w, 28}, 0x303c49);
            ui.text({x + 10, y - 30, w - 16, 28}, text, 0xabcff0);
        };
        section("Modules and features");
        for (auto &[key, label] : model_.labels) {
            if (!next())
                continue;
            auto &option = target.options.at(key);
            const auto &mode = model_.mode(selected_, key);
            bool on = mode != "OFF", edit = option.toggleable();
            Box hit{x + 6, y - 29, std::min(245, w / 2), 26};
            if (edit && ui.hover(hit))
                ui.fill(hit, 0x373b40);
            Box check{x + 10, y - 24, 16, 16};
            ui.fill(check, edit && on ? 0x325d89 : 0x232529);
            ui.outline(check, edit ? 0x8497a6 : 0x54565a);
            if (on)
                ui.text(check, "x", edit ? 0xffffff : 0x9a9ca0, true);
            ui.text({x + 36, y - 29, hit.w - 32, 26}, label, edit ? 0xe1e4e8 : 0x92969a);
            if (edit && ui.click(hit)) {
                model_.set(selected_, key, on ? "OFF" : option.enabled());
                changed();
                return;
            }
            int detail = x + hit.w + 10;
            if (option.accepts("PORTABLE")) {
                bool alternative = option.accepts("ON") && on;
                if (ui.button({detail, y - 28, 100, 23}, mode == "ON" ? "Native" : "Portable", false, alternative)) {
                    model_.set(selected_, key, mode == "ON" ? "PORTABLE" : "ON");
                    changed();
                }
                detail += 110;
            }
            ui.text({detail, y - 29, x + w - detail, 26}, option.reason, 0xaaaaaa);
        }
        section("Platform capabilities");
        for (auto &[key, value] : target.facts) {
            if (!next())
                continue;
            ui.text({x + 10, y - 29, 172, 26}, key, 0xa3b2bf);
            ui.text({x + 186, y - 29, w - 190, 26}, value, 0xdddddd);
        }
    }

  public:
    Status open(const std::filesystem::path &root, const std::filesystem::path &build) {
        root_ = root;
        if (auto status = model_.open(root, build); !status)
            return status;
        selected_ = model_.active.at(model_.host);
        return {};
    }
    bool saved() const noexcept { return saved_; }
    bool typing() const noexcept { return typing_; }
    bool draw(Surface &ui, const auto &events, Window *window) {
        bool close = window && window->isKeyPressed(Key::Escape);
        if (typing_)
            for (auto &e : events) {
                if (!e.text.empty())
                    TextInput::insert(name_, e.text, true);
                else if (auto status = TextInput::edit(name_, e.key, window, true); !status)
                    notify(std::move(status), {});
            }
        ui.fill({0, 0, ui.width, ui.height}, 0x1e2023);
        int width = std::min(1180, ui.width - 32), x = (ui.width - width) / 2;
        ui.text({x, 10, 190, 30}, dirty_ ? "Platforms *" : "Platforms", 0xf0f0f0);
        if (ui.button({x + 156, 12, 116, 26}, "Configure", !comparison_)) {
            comparison_.reset();
            offset_ = 0;
        }
        if (ui.button({x + 278, 12, 116, 26}, "Compare", bool(comparison_))) {
            comparison_.emplace(model_);
            typing_ = false;
            offset_ = column_ = 0;
        }
        if (ui.button({x + width - 198, 12, 88, 26}, "Apply", false, dirty_)) {
            auto result = model_.save();
            if (result) {
                saved_ = true;
                dirty_ = confirm_ = false;
            }
            notify(std::move(result), "Saved game.platforms.json. Rebuild to apply.");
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
            ui.text(box, "Enlarge the editor window", 0xaaaaaa, true);
        else if (comparison_)
            compare(ui, box);
        else
            settings(ui, box);
        ui.text({x, ui.height - 38, width, 30},
                message_.empty() ? "Scroll to view capabilities. Profiles are applied per target." : message_,
                error_ ? 0xff9988 : 0xb5c7d8);
        return true;
    }
};
}
