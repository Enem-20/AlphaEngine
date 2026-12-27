#pragma once

#include "Project.hpp"
#include "ScriptInspector.hpp"

namespace Editor {

class HistoryPanel {
    bool code_{};
    unsigned shown_{};
    int first_{};
    struct Row {
        unsigned id, parent;
        int lane;
        std::string_view label;
        bool fork;
        int lastChild{};
    };
    std::vector<Row> rows_;

    unsigned tree(Surface& ui, Box b, const auto& history, bool enabled) {
        rows_.clear();
        int parents[258]{};
        history.each(
            [&](unsigned id, unsigned parent, const std::string& label, int depth, std::size_t children) {
                int lane = 0;
                if (depth) {
                    auto& p = rows_[parents[depth - 1]];
                    lane = p.lane + int(p.fork);
                    p.lastChild = int(rows_.size());
                }
                parents[depth] = int(rows_.size());
                rows_.push_back({id, parent, lane, label, children > 1});
            });
        const int count = int(rows_.size()), visible = std::max(1, b.h / 23);
        if (shown_ != history.head()) {
            shown_ = history.head();
            auto it = std::ranges::find(rows_, shown_, &Row::id);
            first_ = int(it - rows_.begin()) - visible / 2;
        }
        first_ = std::clamp(first_ + ui.scroll(b), 0, std::max(0, count - visible));
        unsigned chosen = 0;
        const int lanes = std::max(0, (b.w - 180) / 16);
        for (int i = 0; i < std::min(count, first_ + visible); ++i) {
            const auto& row = rows_[i];
            if (!row.fork || row.lastChild < first_ || row.lane >= lanes)
                continue;
            int top = std::max(0, (i - first_) * 23 + 11);
            int end = std::min(visible * 23, (row.lastChild - first_) * 23 + 11);
            ui.rawFill({b.x + 14 + row.lane * 16, b.y + top, 1, end - top}, 0x818181);
        }
        for (int i = first_; i < std::min(count, first_ + visible); ++i) {
            const auto& row = rows_[i];
            Box line{b.x, b.y + (i - first_) * 23, b.w, 22};
            bool head = row.id == history.head(), saved = row.id == history.saved();
            if (head || ui.hover(line))
                ui.fill(line, head ? Palette::accent : Palette::hover);
            int x = line.x + 14 + std::min(row.lane, lanes) * 16;
            unsigned color = saved ? Palette::success : head ? 0xffffff : Palette::muted;
            if (row.parent) {
                bool branch = i > 0 && rows_[i - 1].id != row.parent;
                if (row.lane <= lanes && (branch || (i > 0 && rows_[i - 1].fork))) {
                    ui.rawFill({x - 16, line.y - 1, 1, 13}, color);
                    ui.rawFill({x - 16, line.y + 11, 16, 1}, color);
                } else
                    ui.rawFill({x, line.y - 1, 1, 12}, color);
            }
            if (i + 1 < count && rows_[i + 1].parent == row.id)
                ui.rawFill({x, line.y + 11, 1, 12}, color);
            ui.rawFill({x - 3, line.y + 8, 7, 7}, color);
            auto name = "#" + std::to_string(row.id);
            if (i && rows_[i - 1].id != row.parent)
                name += "  from #" + std::to_string(row.parent);
            name += "   ";
            name += row.label;
            ui.text({x + 10, line.y, b.x + b.w - x - (saved ? 75 : 13), 22}, name,
                    head ? 0xffffff : Palette::text);
            if (saved)
                ui.text({b.x + b.w - 58, line.y, 56, 22}, "Saved", Palette::success);
            if (enabled && ui.click(line))
                chosen = row.id;
        }
        return chosen;
    }

  public:
    bool open{};
    void toggle(bool code) {
        open = !open;
        if (open) {
            code_ = code;
            shown_ = 0;
        }
    }
    void draw(Surface& ui, Box b, Document& doc, ScriptInspector& script, bool enabled, auto&& restore,
              bool popup = false) {
        if (b.w < 150 || b.h < 50)
            return;
        ui.fill(b, Palette::background);
        if (popup)
            ui.outline(b, 0x171717);
        const int y = b.y + 4;
        if (ui.button({b.x + 5, y, 61, 23}, "Scene", !code_)) {
            code_ = false;
            shown_ = 0;
        }
        if (ui.button({b.x + 68, y, 54, 23}, "Code", code_, !script.document().path.empty())) {
            code_ = true;
            shown_ = 0;
        }
        const int right = b.x + b.w - (popup ? 34 : 4);
        if (popup && ui.button({right + 3, y, 26, 23}, "x"))
            open = false;
        auto drawHistory = [&](const auto& h) {
            if (right - b.x >= 230) {
                ui.text({b.x + 132, y, right - b.x - 236, 23},
                        code_ ? script.document().path.filename().string() : "History", Palette::muted);
                if (ui.button({right - 102, y, 50, 23}, "Undo", false, enabled && h.target(false)))
                    return h.target(false);
                if (ui.button({right - 51, y, 50, 23}, "Redo", false, enabled && h.target(true)))
                    return h.target(true);
            }
            return tree(ui, {b.x + 4, b.y + 31, b.w - 8, b.h - 32}, h, enabled);
        };
        if (code_) {
            if (auto id = drawHistory(script.document().history()))
                script.checkout(id);
        } else if (auto id = drawHistory(doc.history())) {
            doc.checkout(id);
            restore();
        }
    }
};
}
