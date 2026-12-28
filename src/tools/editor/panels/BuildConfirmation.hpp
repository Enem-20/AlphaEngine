#pragma once
#include "BuildOperation.hpp"
#include "GameBuildPlan.hpp"
#include "Surface.hpp"
#include "../core/Utf8.hpp"

namespace Editor {
struct BuildConfirmation {
    enum class Action { Wait, Cancel, Confirm };

  private:
    friend Status checkBuildConfirmation(Surface&);
    struct Line {
        int target;
        bool heading;
        std::string text;
    };
    std::vector<Line> lines_;
    int offset_{};

    static std::string_view description(BuildOperation operation) {
        switch (operation) {
        case BuildOperation::Clean: return "Delete the listed build folders and all their contents.";
        case BuildOperation::Rebuild: return "Delete the listed build folders, then build each target again.";
        case BuildOperation::Reconfigure: return "Clear the CMake cache and configure each target without compiling.";
        case BuildOperation::Build: return "Build the game for the selected targets.";
        }
        return {};
    }
    void wrap(int target, bool heading, std::string_view text, int columns) {
        while (!text.empty()) {
            auto tail = text;
            std::size_t separator{};
            for (int n = 0; n < columns && !tail.empty(); ++n) {
                char32_t point{};
                if (Utf8::next(tail, point) && (point == '/' || (target < 0 && point == ' ')))
                    separator = text.size() - tail.size();
            }
            const auto length = !tail.empty() && separator ? separator : text.size() - tail.size();
            lines_.push_back({target, heading, std::string(text.substr(0, length))});
            text.remove_prefix(length);
        }
    }

  public:
    Action draw(Surface& ui, Window* window, BuildOperation operation, const std::vector<GameBuildPlan::Job>& jobs) {
        auto pressed = [&](Key key) { return window && window->isKeyPressed(key); };
        if (pressed(Key::Escape)) return Action::Cancel;
        const int width = std::min(780, ui.width - 24);
        const int columns = std::max(1, (width - 60) / 9);
        lines_.clear();
        wrap(-1, false, description(operation), columns);
        const int descriptionLines = int(lines_.size());
        for (int i = 0; i < int(jobs.size()); ++i) {
            wrap(i, true, jobs[i].id, columns);
            const auto path = jobs[i].directory.generic_u8string();
            wrap(i, false, std::string_view(reinterpret_cast<const char*>(path.data()), path.size()), columns);
        }
        constexpr int row = 22;
        const int header = 52 + row * descriptionLines;
        const int height = std::min(ui.height - 24, 512);
        const int count = int(lines_.size()) - descriptionLines;
        const int visible = std::max(1, std::min(count, (height - header - 54) / row));
        const int total = header + visible * row + 54;
        const Box box{(ui.width - width) / 2, (ui.height - total) / 2, width, total};
        const int x = box.x + 14, right = box.x + width - 14;
        ui.fill(box, Palette::panel);
        ui.outline(box, Palette::focus);
        ui.text({x, box.y + 10, width - 124, 25}, buildTitle(operation), Palette::heading);
        ui.text({right - 94, box.y + 10, 94, 25},
                std::to_string(jobs.size()) + (jobs.size() == 1 ? " target" : " targets"), Palette::secondary, true);
        for (int i = 0; i < descriptionLines; ++i)
            ui.text({x, box.y + 40 + row * i, width - 28, row}, lines_[i].text,
                    operation == BuildOperation::Build ? Palette::text : Palette::warning);

        const Box list{x, box.y + header, width - 28, visible * row};
        const int limit = std::max(0, count - visible);
        offset_ += ui.scroll(box);
        if (pressed(Key::PageDown)) offset_ += visible;
        if (pressed(Key::PageUp)) offset_ -= visible;
        if (pressed(Key::Home)) offset_ = 0;
        if (pressed(Key::End)) offset_ = limit;
        offset_ = std::clamp(offset_, 0, limit);
        ui.fill(list, Palette::inset);
        for (int i = 0; i < visible && i < count; ++i) {
            const auto& line = lines_[descriptionLines + offset_ + i];
            const int y = list.y + row * i;
            if (line.target % 2) ui.fill({x, y, list.w, row}, Palette::surface);
            ui.text({x + (line.heading ? 8 : 17), y, list.w - 26, row}, line.text,
                    line.heading ? Palette::heading : Palette::text, false, true);
        }
        if (limit) {
            const int size = std::max(8, list.h * visible / count);
            ui.fill({right - 6, list.y + (list.h - size) * offset_ / limit, 5, size}, Palette::muted);
        }
        const int footer = list.y + list.h + 13;
        if (width >= 430) ui.text({x, footer, width - 274, 28}, limit ? "Scroll or PgUp / PgDn" : "Esc to cancel", Palette::muted);
        const int button = std::min(116, (width - 38) / 2);
        if (ui.button({right - 2 * button - 8, footer, button, 28}, "Cancel")) return Action::Cancel;
        if (ui.button({right - button, footer, button, 28}, buildTitle(operation), true, !jobs.empty()))
            return Action::Confirm;
        return Action::Wait;
    }
};
}
