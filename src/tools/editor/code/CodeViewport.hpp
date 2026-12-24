#pragma once
#include "CodeSearch.hpp"
#include "CodeDiagnostics.hpp"
#include "CodeHelp.hpp"
#include "ContextMenu.hpp"
#include "ScrollBar.hpp"

namespace Editor {
class CodeViewport {
    ScrollBar horizontal_, vertical_;
    void line(Surface& ui, Box area, std::size_t pos, CodeDocument& d) {
        auto end = d.end(pos);
        int column = 0;
        while (pos < end && (column - left) * 9 < area.w) {
            auto start = pos;
            auto color = d.token(pos, end);
            int x = area.x + (column - left) * 9;
            if (d.text[start] == '\t') {
                column += 4;
                continue;
            }
            auto shown = start;
            while (start < pos) {
                if (column < left) shown = d.next(start);
                start = d.next(start);
                ++column;
            }
            if (shown == pos) continue;
            x = std::max(x, area.x);
            ui.text({x, area.y, area.x + area.w - x, area.h},
                    std::string_view(d.text).substr(shown, pos - shown), color, false, true);
        }
    }

  public:
    int pageRows{10}, first{}, left{};
    bool drag{}, reveal{};
    void draw(Surface& ui, CodeDocument& d, int right, int top, const std::string& info, CodeSearch& search_,
              CodeDiagnostics& diagnostics_, ContextMenu<EditorCommand>& context_) {
        int w = ui.width - right, h = ui.height - 63;
        top = search_.draw(ui, d, right, top, reveal);
        diagnostics_.update(d);
        const auto& issue = diagnostics_.message();
        if (!issue.empty()) {
            Box banner{right + 6, top, w - 12, 22};
            ui.fill(banner, 0x482e30);
            auto prefix = diagnostics_.row() < 0 ? "" : "Ln " + std::to_string(diagnostics_.row() + 1) + "  ";
            ui.text({right + 10, top, w - 20, 22}, prefix + issue, 0xffb0a6);
            if (ui.click(banner) && diagnostics_.row() >= 0) {
                search_.close();
                d.move(d.lineStart(diagnostics_.row()));
                reveal = true;
            }
            top += 25;
        }
        auto help = search_.active() ? std::string_view{} : codeHelp(d.hint());
        int helpWidth = std::max(12, (w - 16) / 9);
        int extra = help.empty() ? 0 : (helpWidth < 54 ? 60 : 40);
        int cols = std::max(4, (w - 58) / 9);
        int bar = d.maxColumns() >= cols ? 11 : 0;
        int rows = std::max(1, (ui.height - 48 - extra - bar - top) / 20);
        int x = right + 48, y = top;
        pageRows = std::max(1, rows - 1);
        int row = d.row(d.cursor), col = d.column(d.cursor);
        if (reveal) {
            first = std::clamp(first, row - rows + 1, row);
            left = std::clamp(left, col - cols + 1, col);
            reveal = false;
        }
        if (!ui.gestures.shift) first += ui.scroll({right, 40, w, h});
        horizontal_.horizontal(ui, {x, y, cols * 9, rows * 20 + bar}, cols, d.maxColumns() + 1, left);
        int lines = d.lineCount();
        Box page{x, y, cols * 9, rows * 20};
        if (ui.scroll({right, 40, w, h})) context_.close();
        if ((ui.gestures.pressed & Editor::RightButton) && ui.hover(page)) {
            auto line = first + int(ui.mouse.y - y) / 20;
            auto at = line >= lines ? d.text.size()
                                    : d.atColumn(d.lineStart(line), left + int((ui.mouse.x - x + 4) / 9));
            if (d.cursor == d.anchor || at < std::min(d.anchor, d.cursor) ||
                at >= std::max(d.anchor, d.cursor))
                d.move(at);
            d.choices.clear();
            drag = false;
            search_.close();
            context_.open(int(ui.mouse.x), int(ui.mouse.y));
        }
        ui.fill({right, y, w, page.h}, 0x202124);
        vertical_.vertical(ui, {right, y, w, page.h}, rows, lines, first);
        int contentWidth = w - (lines > rows ? ScrollBar::thickness : 0);
        auto pos = d.lineStart(first);
        int cx = x + (col - left) * 9, cy = y + (row - first) * 20;
        int suggestions = std::min(6, int(d.choices.size()));
        int start = std::max(0, d.choice - suggestions + 1);
        Box menu{std::clamp(cx, x, std::max(x, ui.width - 181 - ScrollBar::thickness)), cy + 20, 179,
                 suggestions * 21};
        if (menu.y + menu.h > y + page.h) menu.y = cy - menu.h;
        bool popup = suggestions && row >= first && row < first + rows;
        if (ui.mouse.pressed && ui.hover(page)) search_.close();
        if (ui.mouse.pressed) drag = !context_.active() && ui.hover(page) && !(popup && ui.hover(menu));
        if (!ui.mouse.down && !ui.mouse.pressed) drag = false;
        for (int n = first; n < std::min(lines, first + rows); ++n) {
            auto stop = d.end(pos);
            int top = y + (n - first) * 20;
            if (row == n) ui.fill({right, top, contentWidth, 20}, 0x292e33);
            if (drag && ui.hover({x, top, page.w, 20})) {
                auto at = d.atColumn(pos, left + int((ui.mouse.x - x + 4) / 9));
                d.move(at, !ui.mouse.pressed);
                if (ui.mouse.pressed && ui.gestures.twice && at < stop) {
                    auto isWord = [&](std::size_t i) {
                        return CodeDocument::word(d.text[i]) || static_cast<unsigned char>(d.text[i]) >= 128;
                    };
                    if (isWord(at)) {
                        while (d.anchor > pos && isWord(d.prev(d.anchor))) d.anchor = d.prev(d.anchor);
                        while (d.cursor < stop && isWord(d.cursor)) d.cursor = d.next(d.cursor);
                    }
                    drag = false;
                }
                popup = false;
            }
            if (!context_.active() && ui.click({right, top, 46, 20})) {
                search_.close();
                d.move(pos);
                d.move(std::min(d.text.size(), stop + 1), true);
                popup = false;
            }
            search_.highlight(ui, d, {x, top, page.w, 20}, pos, stop, left);
            auto [a, b] = std::minmax(d.cursor, d.anchor);
            if (a != b && a <= stop && b >= pos) {
                int l = std::clamp(d.column(std::max(a, pos)) - left, 0, cols);
                int r = std::clamp(d.column(std::min(b, stop)) - left, 0, cols);
                ui.fill({x + l * 9, top, (r - l) * 9, 20}, 0x34577a);
            }
            ui.text({right + 4, top, 40, 20}, std::to_string(n + 1),
                    diagnostics_.row() == n ? 0xff8276
                    : row == n              ? 0xdadada
                                            : 0x82898f,
                    true);
            line(ui, {x, top, page.w, 20}, pos, d);
            if (!search_.active() && row == n && cx >= x && cx < x + page.w)
                ui.fill({cx, top + 1, 1, 18}, 0xffffff);
            pos = stop + 1;
        }
        int hovered = -1;
        if (popup) {
            ui.fill(menu, 0x353535);
            for (int i = 0; i < suggestions; ++i) {
                Box b{menu.x, menu.y + 21 * i, menu.w, 21};
                if (ui.hover(b)) hovered = i + start;
                if (d.choice == i + start || ui.hover(b)) ui.fill(b, 0x325c87);
                ui.text({b.x + 6, b.y, b.w - 10, b.h}, d.choices[start + i]);
                if (ui.click(b)) {
                    d.choice = start + i;
                    d.accept();
                    reveal = true;
                    break;
                }
            }
            ui.outline(menu, 0x636363);
        }
        auto hint = search_.active() ? search_.help() : d.hint(hovered);
        help = codeHelp(hint);
        if (extra && !help.empty() && !search_.active()) {
            auto topHelp = ui.height - 48 - extra;
            ui.text({right + 8, topHelp, w - 16, 20}, hint, 0x90caff);
            auto split = help.size() > std::size_t(helpWidth) ? help.rfind(' ', helpWidth) : help.npos;
            ui.text({right + 8, topHelp + 20, w - 16, 20}, help.substr(0, split));
            if (split != help.npos) ui.text({right + 8, topHelp + 40, w - 16, 20}, help.substr(split + 1));
            hint = {};
        }
        ui.text({right + 8, ui.height - 48, w - 12, 23},
                "Ln " + std::to_string(row + 1) + "   Col " + std::to_string(col + 1) + "     " +
                    (hint.empty() ? info : std::string(hint)),
                0xbdbdbd);
    }
};
}
