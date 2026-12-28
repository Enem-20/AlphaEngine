#pragma once
#include "CodeSearch.hpp"
#include "DebugMarkers.hpp"
#include "CodeDiagnostics.hpp"
#include "CodeHelp.hpp"
#include "ContextMenu.hpp"
#include "ScrollBar.hpp"
#include "CodeServices.hpp"

namespace Editor {
class CodeViewport {
    static void tooltip(Surface& ui, Box page, std::string_view value, int x, int y) {
        if (value.empty() || page.w < 100 || page.h < 64) return;
        const int width = std::min(480, page.w);
        const auto columns = std::size_t((width - 16) / 9);
        std::array<std::string_view, 7> rows;
        int count = 0;
        while (!value.empty() && count < std::min(int(rows.size()), (page.h - 10) / 20)) {
            auto end = std::min(value.find('\n'), value.size());
            if (end > columns) {
                auto space = value.rfind(' ', columns);
                end = space == value.npos || space < columns / 2 ? columns : space;
                while (end && (value[end] & 0xc0) == 0x80) --end;
            }
            auto line = value.substr(0, end);
            value.remove_prefix(end);
            if (value.starts_with('\n') || value.starts_with(' ')) value.remove_prefix(1);
            else if (!end) break;
            if (!line.empty() && !line.starts_with("```")) rows[count++] = line;
        }
        if (!count) return;
        int height = count * 20 + 10;
        Box box{std::clamp(x, page.x, page.x + page.w - width),
                std::clamp(y + height + 23 > page.y + page.h ? y - height - 6 : y + 23,
                           page.y, page.y + page.h - height), width, height};
        ui.fill(box, Palette::panel);
        ui.outline(box, Palette::divider);
        for (int i = 0; i < count; ++i)
            ui.text({box.x + 8, box.y + 5 + i * 20, width - 16, 20}, rows[i], i ? Palette::text : Palette::heading);
    }
    ScrollBar horizontal_, vertical_;
    struct Row { std::size_t start, stop; int number, column; };
    std::vector<Row> wrapped_;
    int wrapWidth_{};
    unsigned wrapRevision_{};
    std::filesystem::path wrapPath_;
    void layout(const CodeDocument& d, int cols) {
        if (wrapWidth_ == cols && wrapRevision_ == d.history().head() && wrapPath_ == d.path) return;
        wrapWidth_ = cols;
        wrapRevision_ = d.history().head();
        wrapPath_ = d.path;
        wrapped_.clear();
        for (int n = 0; n < d.lineCount(); ++n) {
            auto start = d.lineStart(n), end = d.end(start);
            int column = 0;
            do {
                auto stop = start, space = start;
                int width = 0, spaceWidth = 0;
                while (stop < end) {
                    const int step = d.text[stop] == '\t' ? 4 : 1;
                    if (width + step > cols) break;
                    width += step;
                    const bool separator = d.text[stop] == ' ' || d.text[stop] == '\t';
                    stop = d.next(stop);
                    if (separator) { space = stop; spaceWidth = width; }
                }
                if (stop < end && space > start) { stop = space; width = spaceWidth; }
                wrapped_.push_back({start, stop, n, column});
                column += width;
                start = stop;
            } while (start < end);
        }
    }
    void line(Surface& ui, Box area, std::size_t startOfLine, std::size_t stop, int left, CodeDocument& d) {
        auto pos = startOfLine;
        auto end = d.end(pos);
        int column = 0;
        while (pos < stop && (column - left) * 9 < area.w) {
            auto start = pos;
            auto color = d.token(pos, end);
            pos = std::min(pos, stop);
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
    DebugMarkers* markers{};
    int pageRows{10}, first{}, left{};
    bool drag{}, reveal{}, wrap{};
    void resetWrap() { wrapWidth_ = 0; }
    void toggleWrap() { wrap = !wrap; first = left = 0; reveal = true; }
    void vertical(CodeDocument& document, int step, bool extend) {
        if (!wrap || !wrapWidth_) {
            document.vertical(step, extend);
            return;
        }
        layout(document, wrapWidth_);
        const auto current = std::prev(std::ranges::upper_bound(wrapped_, document.cursor, {}, &Row::start));
        const int next = std::clamp(int(current - wrapped_.begin()) + step, 0, int(wrapped_.size()) - 1);
        const auto& target = wrapped_[next];
        const int column = document.column(document.cursor) - current->column;
        auto position = document.atColumn(target.start, column);
        if (next + 1 < int(wrapped_.size()) && wrapped_[next + 1].number == target.number &&
            position >= target.stop)
            position = document.prev(target.stop);
        document.move(std::min(position, target.stop), extend);
    }
    void draw(Surface& ui, CodeDocument& d, int right, int top, const std::string& info, CodeSearch& search_,
              CodeDiagnostics& diagnostics_, ContextMenu<EditorCommand>& context_, CodeServices& service) {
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
        int bar = !wrap && d.maxColumns() >= cols ? 11 : 0;
        if (wrap) layout(d, cols);
        auto visual = [&](int n) -> Row {
            if (wrap) return wrapped_[n];
            auto start = d.lineStart(n);
            return {start, d.end(start), n, 0};
        };
        int lines = wrap ? int(wrapped_.size()) : d.lineCount();
        auto position = [&](int n, int column) {
            if (n >= lines) return d.text.size();
            auto segment = visual(std::max(0, n));
            return std::min(segment.stop, d.atColumn(segment.start, column));
        };
        int rows = std::max(1, (ui.height - 48 - extra - bar - top) / 20);
        int x = right + 48, y = top;
        pageRows = std::max(1, rows - 1);
        int row = d.row(d.cursor), col = d.column(d.cursor);
        const int cursorRow = wrap ? int(std::ranges::upper_bound(wrapped_, d.cursor, {}, &Row::start) -
                                          wrapped_.begin()) - 1 : row;
        if (reveal) {
            if (markers && markers->line == row + 1 && markers->current == d.path)
                first = cursorRow - rows / 2;
            else first = std::clamp(first, cursorRow - rows + 1, cursorRow);
            left = std::clamp(left, col - cols + 1, col);
            reveal = false;
        }
        if (!ui.gestures.shift) first += ui.scroll({right, top, w, std::max(1, ui.height-top-48)});
        if (wrap) left = 0;
        else horizontal_.horizontal(ui, {x, y, cols * 9, rows * 20 + bar}, cols, d.maxColumns() + 1, left);
        first = std::clamp(first, 0, std::max(0, lines - rows));
        Box page{x, y, cols * 9, rows * 20};
        if (ui.scroll({right, 40, w, h})) context_.close();
        if ((ui.gestures.pressed & Editor::RightButton) && ui.hover(page)) {
            auto line = first + int(ui.mouse.y - y) / 20;
            auto at = position(line, left + int((ui.mouse.x - x + 4) / 9));
            if (d.cursor == d.anchor || at < std::min(d.anchor, d.cursor) ||
                at >= std::max(d.anchor, d.cursor))
                d.move(at);
            d.choices.clear();
            drag = false;
            search_.close();
            context_.open(int(ui.mouse.x), int(ui.mouse.y));
        }
        ui.fill({right, y, w, page.h}, Palette::inset);
        vertical_.vertical(ui, {right, y, w, page.h}, rows, lines, first);
        int contentWidth = w - (lines > rows ? ScrollBar::thickness : 0);
        int cx = x + (col - left - visual(cursorRow).column) * 9, cy = y + (cursorRow - first) * 20;
        int suggestions = std::min(6, int(d.choices.size()));
        int start = std::max(0, d.choice - suggestions + 1);
        Box menu{std::clamp(cx, x, std::max(x, ui.width - 181 - ScrollBar::thickness)), cy + 20, 179,
                 suggestions * 21};
        if (menu.y + menu.h > y + page.h) menu.y = cy - menu.h;
        bool popup = suggestions && cursorRow >= first && cursorRow < first + rows;
        std::size_t hover = std::string::npos;
        if (service.enabled() && !popup && !context_.active() && !search_.active() && ui.hover(page) && !ui.mouse.down) {
            int n = first + int(ui.mouse.y - y) / 20;
            auto at = position(n, left + int((ui.mouse.x - x) / 9));
            if (n < lines && at < visual(n).stop && CodeDocument::word(d.text[at])) {
                while (at && CodeDocument::word(d.text[at-1])) --at;
                hover = at;
            }
        }
        service.hover(hover);
        if (ui.mouse.pressed && ui.hover(page)) search_.close();
        if (ui.mouse.pressed) drag = !context_.active() && ui.hover(page) && !(popup && ui.hover(menu));
        if (!ui.mouse.down && !ui.mouse.pressed) drag = false;
        const bool debug = markers && DebugMarkers::supports(d.path);
        const bool stopped = debug && markers->current == d.path;
        for (int n = first; n < std::min(lines, first + rows); ++n) {
            auto [pos, stop, logical, column] = visual(n);
            int top = y + (n - first) * 20;
            if (cursorRow == n) ui.fill({right, top, contentWidth, 20}, Palette::section);
            if (debug && !column) {
                if (stopped && markers->line == logical + 1)
                    ui.fill({right, top, contentWidth, 20}, Palette::selection);
                if (!context_.active() && ui.click({right, top, 44, 20}))
                    markers->toggle(d.path, logical + 1);
                auto found = markers->points.find(d.path);
                if (found != markers->points.end() && found->second.contains(logical + 1))
                    ui.fill({right+2, top+6, 7, 8}, Palette::error);
                if (stopped && markers->line == logical + 1)
                    ui.fill({right+41, top+2, 3, 16}, Palette::heading);
            }
            if (drag && ui.hover({x, top, page.w, 20})) {
                auto at = position(n, left + int((ui.mouse.x - x + 4) / 9));
                d.move(at, !ui.mouse.pressed);
                if (ui.mouse.pressed && ui.gestures.control) {
                    service.request(LspAction::Definition, d);
                    drag = false;
                }
                if (ui.mouse.pressed && ui.gestures.thrice) {
                    d.selectLine(at);
                    drag = false;
                } else if (ui.mouse.pressed && ui.gestures.twice && at < stop) {
                    d.selectWord(at);
                    drag = false;
                }
                popup = false;
            }
            if (!context_.active() && ui.click({right, top, 46, 20})) {
                search_.close();
                d.selectLine(pos);
                popup = false;
            }
            search_.highlight(ui, d, {x, top, page.w, 20}, pos, stop, left + column);
            auto [a, b] = std::minmax(d.cursor, d.anchor);
            if (a != b && a <= stop && b >= pos) {
                int l = std::clamp(d.column(std::max(a, pos)) - left - column, 0, cols);
                int r = std::clamp(d.column(std::min(b, stop)) - left - column, 0, cols);
                ui.fill({x + l * 9, top, (r - l) * 9, 20}, Palette::selection);
            }
            ui.text({right + 4, top, 40, 20}, column ? "" : std::to_string(logical + 1),
                    diagnostics_.row() == logical ? Palette::error
                    : cursorRow == n              ? Palette::text
                                            : Palette::muted,
                    true);
            line(ui, {x, top, page.w, 20}, d.lineStart(logical), stop, left + column, d);
            if (!search_.active() && cursorRow == n && cx >= x && cx < x + page.w)
                ui.fill({cx, top + 1, 1, 18}, Palette::text);
        }
        int hovered = -1;
        if (popup) {
            ui.fill(menu, Palette::panel);
            for (int i = 0; i < suggestions; ++i) {
                Box b{menu.x, menu.y + 21 * i, menu.w, 21};
                if (ui.hover(b)) hovered = i + start;
                if (d.choice == i + start || ui.hover(b)) ui.fill(b, Palette::accent);
                ui.text({b.x + 6, b.y, b.w - 10, b.h}, d.choices[start + i]);
                if (ui.click(b)) {
                    d.choice = start + i;
                    d.accept();
                    reveal = true;
                    break;
                }
            }
            ui.outline(menu, Palette::divider);
        }
        auto hint = search_.active() ? search_.help() : d.hint(hovered);
        help = codeHelp(hint);
        if (extra && !help.empty() && !search_.active()) {
            auto topHelp = ui.height - 48 - extra;
            ui.text({right + 8, topHelp, w - 16, 20}, hint, Palette::heading);
            auto split = help.size() > std::size_t(helpWidth) ? help.rfind(' ', helpWidth) : help.npos;
            ui.text({right + 8, topHelp + 20, w - 16, 20}, help.substr(0, split));
            if (split != help.npos) ui.text({right + 8, topHelp + 40, w - 16, 20}, help.substr(split + 1));
            hint = {};
        }
        if (!context_.active() && !search_.active() && !drag) {
            if (!popup) tooltip(ui, page, service.help(), hover == std::string::npos ? cx : int(ui.mouse.x),
                                hover == std::string::npos ? cy : int(ui.mouse.y));
            else if (hint.contains('\n')) tooltip(ui, page, hint, menu.x, menu.y - 170);
        }
        ui.text({right + 8, ui.height - 48, w - 12, 23},
                "Ln " + std::to_string(row + 1) + "   Col " + std::to_string(col + 1) + "     " +
                    (hint.empty() ? (service.supported() ? std::string(service.status()) + "   F12   Shift+F12   F2" : info)
                                  : std::string(hint.substr(0, hint.find('\n')))),
                Palette::secondary);
    }
};
}
