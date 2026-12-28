#pragma once
#include "CodeSearch.hpp"
#include "CodeLayout.hpp"
#include <span>
#include "DebugMarkers.hpp"
#include "CodeIssues.hpp"
#include "CodeHelp.hpp"
#include "ContextMenu.hpp"
#include "ScrollBar.hpp"
#include "CodeServices.hpp"
#include "CodeHighlight.hpp"
#include "CrossSymbols.hpp"

namespace Editor {
class CodeViewport {
    struct Token {
        std::size_t start{std::string::npos}, end{};
        Box box{};
    };
    std::string details_;
    std::string_view details(std::string_view signature) {
        auto description = codeHelp(signature);
        if (description.empty()) return signature;
        details_.assign(signature).append("\n").append(description);
        return details_;
    }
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
    CodeLayout layout_;
    using Row = CodeLayout::Row;
    CodeHighlight highlight_;
    Token line(Surface& ui, Box area, Row row, int left, const CodeDocument& d) {
        Token hit;
        const bool inspect = ui.hover(area);
        CodeLayout::paint(d, row, left, (area.w + 8) / 9,
            [&](auto token, auto end, int column, int width, auto color) {
                const int x = area.x + column * 9;
                const int space = area.x + area.w - x;
                if (inspect && CodeDocument::word(d.text[token]) && color != Palette::codeNumber &&
                    color != Palette::codeKeyword && color != Palette::codeComment && color != Palette::codeString) {
                    Box bounds{x, area.y, std::min(space, width * 9), area.h};
                    if (ui.hover(bounds)) hit = {token, end, bounds};
                }
            },
            [&](int column, auto shown, auto color) {
                highlight_.paint(std::size_t(shown.data() - d.text.data()), column, shown, color,
                                 [&](int at, std::string_view part, unsigned ink) {
                    const int x = area.x + at * 9;
                    ui.text({x, area.y, area.x + area.w - x, area.h}, part, ink, false, true);
                });
            });
        return hit;
    }

  public:
    CodeIssues issues;
    DebugMarkers* markers{};
    int pageRows{10}, first{}, left{};
    bool drag{}, reveal{}, wrap{}, hideSignature{};
    void resetWrap() { layout_.reset(); }
    void toggleWrap() { wrap = !wrap; first = left = 0; reveal = true; }
    void vertical(CodeDocument& document, int step, bool extend) {
        if (wrap && layout_.width()) layout_.vertical(document, step, extend);
        else document.vertical(step, extend);
    }
    bool draw(Surface& ui, CodeDocument& d, int right, int top, const std::string& info, CodeSearch& search_,
              CodeDiagnostics& diagnostics_, ContextMenu<EditorCommand>& context_, CodeServices& service) {
        int w = ui.width - right, h = ui.height - 63;
        top = search_.draw(ui, d, right, top, reveal);
        diagnostics_.update(d);
        const auto list = issues.draw(ui, right, top, d, diagnostics_, service.issues());
        if (list.jumped) {
            search_.close();
            reveal = true;
        }
        const int bottom = ui.height - 48 - list.height;
        int cols = std::max(4, (w - 58) / 9);
        int bar = wrap ? 0 : ScrollBar::thickness + 1;
        const std::span<const Row> wrapped = wrap ? std::span<const Row>(layout_.layout(d, cols)) : std::span<const Row>{};
        auto visual = [&](int n) -> Row {
            if (wrap) return wrapped[n];
            return {d.lineStart(n), d.lineEnd(n), n, 0};
        };
        int lines = wrap ? int(wrapped.size()) : d.lineCount();
        auto position = [&](int n, int column) {
            if (n >= lines) return d.text.size();
            auto segment = visual(std::max(0, n));
            return std::min(segment.stop, d.atColumn(segment.start, column));
        };
        int rows = std::max(1, (bottom - bar - top) / 20);
        int x = right + 48, y = top;
        pageRows = std::max(1, rows - 1);
        int row = d.row(d.cursor), col = d.column(d.cursor);
        const int cursorRow = wrap ? int(std::ranges::upper_bound(wrapped, d.cursor, {}, &Row::start) -
                                          wrapped.begin()) - 1 : row;
        if (reveal) {
            if (markers && markers->line == row + 1 && markers->current == d.path)
                first = cursorRow - rows / 2;
            else first = std::clamp(first, cursorRow - rows + 1, cursorRow);
            left = std::clamp(left, col - cols + 1, col);
            reveal = false;
        }
        if (!ui.gestures.shift) first += ui.scroll({right, top, w, std::max(1, bottom-top)});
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
        const auto last = std::min(lines, first + rows);
        const auto firstLine = visual(first), lastLine = visual(last - 1);
        const auto visibleBegin = firstLine.start, visibleEnd = lastLine.stop;
        auto hints = service.inlays(d, firstLine.number, lastLine.number);
        highlight_.begin(service.semantics(d, visibleBegin, visibleEnd));
        auto& symbols = CrossSymbols::shared();
        auto link = [&](const auto& hit) { highlight_.link(hit.begin, hit.end, hit.definition); };
        if (!wrap && visibleEnd - visibleBegin > std::size_t(cols) * rows * 4) {
            // A single row of minified JSON can contain thousands of references.
            for (auto n = first; n < last; ++n) symbols.each(d, position(n, left), position(n, left + cols), link);
        } else symbols.each(d, visibleBegin, visibleEnd, link);
        int contentWidth = w - (lines > rows ? ScrollBar::thickness : 0);
        int cx = x + (col - left - visual(cursorRow).column) * 9, cy = y + (cursorRow - first) * 20;
        int suggestions = std::min(6, int(d.choices.size()));
        int start = std::max(0, d.choice - suggestions + 1);
        const int menuWidth = std::min(304, page.w);
        Box menu{std::clamp(cx, x, x + page.w - menuWidth), cy + 20, menuWidth, suggestions * 21};
        if (menu.y + menu.h > y + page.h) menu.y = cy - menu.h;
        bool popup = suggestions && cursorRow >= first && cursorRow < first + rows;
        Token token;
        const bool overCode = !context_.active() && ui.hover(page) && !(popup && ui.hover(menu));
        std::optional<CrossSymbols::Hit> symbol;
        std::size_t linkBegin{}, linkEnd{};
        bool deferred{};
        if (overCode && ui.gestures.control && (!drag || ui.mouse.pressed)) {
            const int n = first + int(ui.mouse.y - y) / 20;
            if (n < lines) {
                const auto segment = visual(n);
                const auto at = d.atColumn(segment.start, left + int((ui.mouse.x - x) / 9));
                auto mark = [&](const auto& target) { linkBegin = target.begin; linkEnd = target.end; };
                if (at < segment.stop) {
                    if (auto include = d.includeAt(at)) mark(*include);
                    else if ((symbol = symbols.at(d, at))) mark(*symbol);
                    else deferred = ui.mouse.pressed && symbols.busy() &&
                                    !std::isspace(static_cast<unsigned char>(d.text[at]));
                }
                if ((linkEnd || deferred) && ui.mouse.pressed) {
                    d.move(at);
                    popup = false;
                }
            }
        }
        if (overCode) ui.cursor(page, linkEnd ? CursorShape::Hand : CursorShape::Text);
        if (ui.mouse.pressed) {
            if (overCode) {
                search_.close();
                hideSignature = false;
            }
            drag = overCode && !linkEnd && !deferred && !(ui.gestures.control && service.canNavigate());
        }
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
            const auto hit = line(ui, {x, top, page.w, 20}, {pos, stop, logical, column}, left, d);
            if (!hints.empty() && hints.front().line == logical &&
                (stop == d.text.size() || d.text[stop] == '\n')) {
                const int at = std::max(0, hints.front().column - left - column + 2) * 9;
                if (at + 27 < page.w)
                    ui.text({x + at, top, page.w - at, 20}, hints.front().label, Palette::muted);
                hints = hints.subspan(1);
            }
            if (linkEnd && linkBegin < stop && linkEnd > pos) {
                const int l = std::clamp(d.column(std::max(pos, linkBegin)) - left - column, 0, cols);
                const int r = std::clamp(d.column(std::min(stop, linkEnd)) - left - column, 0, cols);
                ui.fill({x + l * 9, top + 18, (r - l) * 9, 1}, Palette::heading);
            } else if (overCode && hit.end) token = hit;
            if (!search_.active() && cursorRow == n && cx >= x && cx < x + page.w)
                ui.fill({cx, top + 1, 1, 18}, Palette::text);
        }
        if (ui.gestures.control && token.end && !drag && !deferred && service.canNavigate()) {
            ui.cursor(token.box, CursorShape::Hand);
            ui.fill({token.box.x, token.box.y + 18, token.box.w, 1}, Palette::heading);
            if (ui.mouse.pressed) {
                d.move(token.start);
                service.request(LspAction::Definition, d);
                popup = false;
            }
        }
        if (popup || ui.mouse.down || search_.active()) token = {};
        service.hover(token.start, token.end);
        int hovered = -1;
        if (popup) {
            ui.fill(menu, Palette::panel);
            for (int i = 0; i < suggestions; ++i) {
                Box b{menu.x, menu.y + 21 * i, menu.w, 21};
                if (ui.hover(b)) hovered = i + start;
                if (d.choice == i + start || ui.hover(b)) ui.fill(b, Palette::accent);
                const int kindWidth = std::min(94, b.w / 2);
                ui.text({b.x + 6, b.y, b.w - kindWidth - 12, b.h}, d.choices[start + i]);
                ui.text({b.x + b.w - kindWidth, b.y, kindWidth - 4, b.h},
                        kindName(d.choiceKind(start + i)), Palette::secondary);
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
        if (!list.tip.empty()) tooltip(ui, page, list.tip, page.x, bottom);
        else if (!context_.active() && !search_.active() && !drag) {
            if (symbol && !ui.mouse.down) {
                details_.assign(symbol->kind).append("  ").append(symbol->name).append("\nF12  Definition    Shift+F12  References");
                tooltip(ui, page, details_, int(ui.mouse.x), int(ui.mouse.y));
            } else if (!service.hoverHelp().empty())
                tooltip(ui, page, details(service.hoverHelp()), int(ui.mouse.x), token.box.y);
            else if (!hideSignature && cursorRow >= first && cursorRow < first + rows) {
                auto text = service.signatureHelp();
                if (text.empty() && ((popup && (d.isJson() || d.hasSuggestionDetail(hovered))) ||
                                     hint.contains('(') || hint.contains('\n') || !codeHelp(hint).empty())) text = hint;
                if (popup) {
                    const int above = std::min(cy, menu.y) - page.y;
                    const int below = page.y + page.h - std::max(cy + 20, menu.y + menu.h);
                    if (above > below) page.h = above;
                    else { page.y += page.h - below; page.h = below; }
                }
                tooltip(ui, page, details(text), cx, cy);
            }
        }
        ui.text({right + 8, ui.height - 48, w - 12 - CodeIssues::width, 23},
                "Ln " + std::to_string(row + 1) + "   Col " + std::to_string(col + 1) + "     " +
                    (hint.empty() ? (service.supported() ? std::string(service.status()) + "   F12   Shift+F12   F2" : info)
                                  : std::string(hint.substr(0, hint.find('\n')))),
                Palette::secondary);
        return deferred || (linkEnd && ui.mouse.pressed);
    }
};
}
