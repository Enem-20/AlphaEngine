#pragma once

#include "Output.hpp"
#include "Surface.hpp"
#include "TextInput.hpp"

namespace Editor {
class ConsolePanel {
    struct Row {
        unsigned long long id;
        unsigned start, end;
    };
    struct View {
        std::deque<Row> rows;
        unsigned revision{};
        unsigned long long first{}, last{}, selection{};
        int columns{}, offset{}, source{}, severity{};
        std::string search;
        void reset() {
            columns = 0;
            offset = 0;
            selection = 0;
        }
    } transcript_, log_;
    Output& output_;
    enum Focus { None, Command, Filter } focus_{};
    CodeDocument command_, filter_;
    int commandLeft_{}, filterLeft_{};
    std::deque<std::string> history_;
    int previous_{};
    std::string draft_;
    bool visible_{};
    unsigned long long clicked_{}, when_{};
    std::string diagnostic_;
    static constexpr std::string_view verbs[]{
        "help",  "clear", "history", "reset",    "lua ",    "play",      "stop",       "pause", "step",
        "build", "save",  "undo",    "redo",     "new",     "duplicate", "delete",     "focus", "fit",
        "grid",  "snap",  "scene ",  "scenes",   "select ", "objects",   "components", "add ",  "remove ",
        "open ", "echo ", "editor:", "=editor:", "parent ", "unparent"};
    static int nextBreak(std::string_view text, int start, int width) {
        int i = start;
        while (i < int(text.size()) && width-- > 0) {
            ++i;
            while (i < int(text.size()) && (static_cast<unsigned char>(text[i]) & 192) == 128)
                ++i;
        }
        return i;
    }
    void update(View& view, bool output, int columns) {
        const auto& lines = output_.lines;
        if (view.columns == columns && view.revision == output_.revision)
            return;
        const auto first = lines.empty() ? 0 : lines.front().id;
        if (view.columns != columns || !first || first > view.last) {
            view.rows.clear();
            view.last = 0;
            view.offset = 0;
        }
        while (!view.rows.empty() && view.rows.front().id < first)
            view.rows.pop_front();
        if (view.selection < first || !first)
            view.selection = 0;
        const auto previous = int(view.rows.size());
        view.first = first;
        view.revision = output_.revision;
        view.columns = columns;
        for (auto index = view.last ? view.last - first + 1 : 0; index < lines.size(); ++index) {
            const auto& l = lines[index];
            view.last = l.id;
            if ((!output && l.source == Output::Build) || (view.source && l.source + 1 != view.source) ||
                l.level < view.severity)
                continue;
            if (!view.search.empty() && !SDL_strcasestr(l.text.c_str(), view.search.c_str()))
                continue;
            for (unsigned pos = 0; pos < l.text.size();) {
                unsigned end = nextBreak(l.text, pos, columns);
                view.rows.push_back({l.id, pos, end});
                pos = end;
            }
        }
        if (previous && view.offset)
            view.offset += int(view.rows.size()) - previous;
    }
    void copy(const View& view) {
        std::string text;
        for (auto row : view.rows) {
            const auto& l = output_.lines[row.id - view.first];
            if (row.start || (view.selection && view.selection != l.id))
                continue;
            if (!text.empty())
                text += '\n';
            text += l.text;
        }
        if (!text.empty())
            SDL_SetClipboardText(text.c_str());
    }
    void input(Surface& ui, Box b, Focus kind) {
        auto& d = kind == Command ? command_ : filter_;
        auto& left = kind == Command ? commandLeft_ : filterLeft_;
        if (ui.click(b)) {
            focus_ = kind;
            d.move(d.atColumn(0, left + std::max(0, int(ui.mouse.x) - b.x - 2) / 9));
        }
        bool active = focus_ == kind;
        visible_ |= active;
        ui.fill(b, 0x212121);
        ui.outline(b, active ? 0x467dae : 0x151515);
        const int columns = std::max(1, (b.w - 13) / 9);
        const int caret = d.column(d.cursor);
        left = std::clamp(left, std::max(0, caret - columns), caret);
        if (active && d.anchor != d.cursor) {
            int other = std::clamp(d.column(d.anchor) - left, 0, columns);
            ui.fill({b.x + 6 + std::min(caret - left, other) * 9, b.y + 3, std::abs(caret - left - other) * 9,
                     b.h - 6},
                    0x325d89);
        }
        if (d.text.empty() && !active)
            ui.text({b.x + 7, b.y, b.w - 12, b.h},
                    kind == Command ? "Command or Lua    /    help    /    Tab to complete" : "Filter",
                    0xaaaaaa);
        else {
            auto begin = d.atColumn(0, left);
            ui.text({b.x + 6, b.y, b.w - 10, b.h},
                    std::string_view(d.text).substr(begin, d.atColumn(begin, columns) - begin), 0xe0e0e0,
                    false, true);
        }
        if (active && SDL_GetTicks() % 1000 < 620)
            ui.fill({b.x + 6 + 9 * (caret - left), b.y + 4, 1, b.h - 8}, 0xf6f6f6);
    }
    void recall(int delta) {
        if (!previous_)
            draft_ = command_.text;
        previous_ = std::clamp(previous_ + delta, 0, int(history_.size()));
        command_ = {};
        command_.text = previous_ ? history_[history_.size() - previous_] : draft_;
        command_.move(command_.text.size());
    }
    void complete() {
        std::string matches, first;
        for (auto item : verbs)
            if (item.starts_with(command_.text)) {
                if (first.empty())
                    first = item;
                else
                    matches += "  " + std::string(item);
            }
        if (!matches.empty())
            output_.post(Output::Console, first + matches);
        else if (!first.empty()) {
            command_.move(0);
            command_.move(command_.text.size(), true);
            command_.replace(first);
        }
    }
    std::string submit() {
        auto text = std::move(command_.text);
        command_ = {};
        previous_ = 0;
        draft_.clear();
        auto first = text.find_first_not_of(' ');
        if (first == text.npos)
            return {};
        text = text.substr(first, text.find_last_not_of(' ') - first + 1);
        if (history_.empty() || history_.back() != text) {
            history_.push_back(text);
            if (history_.size() > 128)
                history_.pop_front();
        }
        transcript_.offset = 0;
        return text;
    }

  public:
    explicit ConsolePanel(Output& output) : output_(output) {}
    bool focused() const { return focus_ != None; }
    void begin(bool cancel) {
        visible_ = false;
        if (cancel)
            focus_ = None;
    }
    void finish() {
        if (!visible_)
            focus_ = None;
    }
    std::string takeDiagnostic() { return std::exchange(diagnostic_, {}); }
    void showHistory() {
        for (const auto& command : history_)
            output_.post(Output::Console, command);
    }
    std::string events(const std::vector<TextInput::Input>& events) {
        for (const auto& event : events) {
            if (!focused())
                break;
            auto& d = focus_ == Command ? command_ : filter_;
            auto code = event.key.scancode;
            if (!event.text.empty())
                TextInput::insert(d, event.text, true);
            else if (code == SDL_SCANCODE_ESCAPE)
                focus_ = None;
            else if ((event.key.mod & SDL_KMOD_CTRL) && code == SDL_SCANCODE_L)
                output_.clear();
            else if (code == SDL_SCANCODE_RETURN || code == SDL_SCANCODE_KP_ENTER) {
                if (focus_ == Command)
                    return submit();
                focus_ = None;
            } else if (focus_ == Command && (code == SDL_SCANCODE_UP || code == SDL_SCANCODE_DOWN))
                recall(code == SDL_SCANCODE_UP ? 1 : -1);
            else if (focus_ == Command && code == SDL_SCANCODE_TAB)
                complete();
            else
                TextInput::edit(d, event.key, true);
        }
        return {};
    }
    std::string draw(Surface& ui, Box b, bool output) {
        if (b.w < 140 || b.h < 46)
            return {};
        auto& v = output ? log_ : transcript_;
        ui.fill(b, 0x292929);
        auto [x, y, w, h] = b;
        int top = y, bottom = y + h;
        std::string command;
        if (output) {
            constexpr const char* levels[]{"All levels", "Warn +", "Errors"};
            if (ui.button({x + 2, y + 1, 74, 24}, v.source ? Output::names[v.source - 1] : "All",
                          v.source != 0)) {
                v.source = (v.source + 1) % 5;
                v.reset();
            }
            if (w >= 240 && ui.button({x + 78, y + 1, 78, 24}, levels[v.severity], v.severity != 0)) {
                v.severity = (v.severity + 1) % 3;
                v.reset();
            }
            if (w >= 360)
                input(ui, {x + 160, y + 1, w - 282, 24}, Filter);
            if (v.search != filter_.text) {
                v.search = filter_.text;
                v.reset();
            }
            if (w >= 360 && ui.button({x + w - 119, y + 1, 56, 24}, "Copy", v.selection != 0)) {
                update(v, output, std::max(5, (w - 133) / 9));
                copy(v);
            }
            if (ui.button({x + w - 61, y + 1, 59, 24}, "Clear"))
                output_.clear();
            top += 27;
        } else {
            bottom -= 28;
            ui.text({x + 3, bottom, 20, 26}, ">", 0x9ec9f6, true, true);
            input(ui, {x + 24, bottom, w - 87, 26}, Command);
            if (ui.button({x + w - 60, bottom, 58, 26}, "Run")) {
                command = submit();
                focus_ = Command;
                visible_ = true;
            }
        }
        const bool wide = w >= 460;
        const int label = wide ? 124 : 66;
        const int rows = (bottom - top) / 18;
        update(v, output, std::max(5, (w - label - 9) / 9));
        if (!rows)
            return command;
        auto maximum = std::max(0, int(v.rows.size()) - rows);
        v.offset = std::clamp(v.offset - ui.scroll({x, top, w, bottom - top}), 0, maximum);
        if (v.rows.empty())
            ui.text({x + 8, top, w - 16, 20}, output ? "No matching messages" : "Ready", 0xaaaaaa);
        for (int i = 0; i < rows; ++i) {
            auto index = maximum - v.offset + i;
            if (index >= int(v.rows.size()))
                break;
            auto row = v.rows[index];
            const auto& l = output_.lines[row.id - v.first];
            Box area{x, top + i * 18, w - 5, 18};
            if (ui.click(area)) {
                v.selection = v.selection == l.id ? 0 : l.id;
                auto now = SDL_GetTicks();
                if (clicked_ == l.id && now - when_ < 500 && l.source == Output::Build) {
                    diagnostic_ = l.text;
                    clicked_ = 0;
                } else
                    clicked_ = l.id;
                when_ = now;
            }
            if (v.selection == l.id || ui.hover(area))
                ui.fill(area, v.selection == l.id ? 0x325d89 : 0x393939);
            auto color = l.level == Output::Error      ? 0xff9288
                         : l.level == Output::Warning  ? 0xf3c77d
                         : l.source == Output::Console ? 0x9fcdfa
                                                       : 0xd0d0d0;
            if (row.start == 0) {
                if (wide) {
                    char stamp[24];
                    std::snprintf(stamp, sizeof(stamp), "%02llu:%02llu", l.time / 60000, l.time / 1000 % 60);
                    ui.text({x + 7, area.y, 51, 18}, stamp, 0x999999);
                }
                ui.text({x + label - 60, area.y, 59, 18}, Output::names[l.source], color);
            }
            ui.text({x + label, area.y, w - label - 6, 18},
                    std::string_view(l.text).substr(row.start, row.end - row.start), color, false, true);
        }
        if (maximum) {
            int size = std::max(6, rows * rows * 18 / int(v.rows.size()));
            ui.fill({x + w - 4, top + (rows * 18 - size) * (maximum - v.offset) / maximum, 3, size},
                    0x808080);
        }
        return command;
    }
};
}
