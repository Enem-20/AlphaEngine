#pragma once

#include "Output.hpp"
#include "Surface.hpp"
#include "TextInput.hpp"
#include "../core/Ascii.hpp"
#include "../core/Time.hpp"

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
        int columns{}, tableCapacity{}, offset{}, source{}, severity{};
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
    void update(View& view, bool output, int columns, int tableCapacity) {
        const auto& lines = output_.lines;
        const bool resized = view.columns != columns || view.tableCapacity != tableCapacity;
        if (!resized && view.revision == output_.revision)
            return;
        const auto first = lines.empty() ? 0 : lines.front().id;
        if (resized || !first || first > view.last) {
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
        view.tableCapacity = tableCapacity;
        for (auto index = view.last ? view.last - first + 1 : 0; index < lines.size(); ++index) {
            const auto& l = lines[index];
            view.last = l.id;
            if ((!output && l.source == Output::Build) || (view.source && l.source + 1 != view.source) ||
                l.level < view.severity)
                continue;
            if (!view.search.empty() && !asciiCaseContains(l.text, view.search))
                continue;
            for (unsigned pos = 0; pos < l.text.size();) {
                unsigned end = nextBreak(l.text, pos, l.tableColumns ? tableCapacity : columns);
                view.rows.push_back({l.id, pos, end});
                pos = end;
            }
        }
        if (previous && view.offset)
            view.offset += int(view.rows.size()) - previous;
    }
    void copy(const View& view, Alpha::Engine::Window* window) {
        std::string text;
        for (auto row : view.rows) {
            const auto& l = output_.lines[row.id - view.first];
            if (row.start || (view.selection && view.selection != l.id))
                continue;
            if (!text.empty())
                text += '\n';
            text += l.text;
        }
        if (!text.empty()) {
            if (!window) diagnostic_ = "Clipboard unavailable";
            else if (auto status = window->setClipboardText(text); !status) diagnostic_ = status.error();
        }
    }
    void input(Surface& ui, Box b, Focus kind) {
        auto& d = kind == Command ? command_ : filter_;
        auto& left = kind == Command ? commandLeft_ : filterLeft_;
        if (TextInput::field(ui, b, d, left, focus_ == kind,
                             kind == Command ? "Command or Lua    /    help    /    Tab to complete" : "Filter")) {
            focus_ = kind;
            visible_ = true;
        }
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
    std::string events(const std::vector<TextInput::Input>& events, Alpha::Engine::Window* window) {
        for (const auto& event : events) {
            if (!focused())
                break;
            auto& d = focus_ == Command ? command_ : filter_;
            auto code = event.key.scancode;
            if (!event.text.empty())
                TextInput::insert(d, event.text, true);
            else if (code == Alpha::Engine::Key::Escape)
                focus_ = None;
            else if ((event.key.mod & Alpha::Engine::KeyModifier::Control) && code == Alpha::Engine::Key::L)
                output_.clear();
            else if (code == Alpha::Engine::Key::Enter || code == Alpha::Engine::Key::NumpadEnter) {
                if (focus_ == Command)
                    return submit();
                focus_ = None;
            } else if (focus_ == Command && (code == Alpha::Engine::Key::Up || code == Alpha::Engine::Key::Down))
                recall(code == Alpha::Engine::Key::Up ? 1 : -1);
            else if (focus_ == Command && code == Alpha::Engine::Key::Tab)
                complete();
            else
                (void)TextInput::edit(d, event.key, window, true);
        }
        return {};
    }
    std::string draw(Surface& ui, Box b, bool output, Alpha::Engine::Window* window) {
        if (b.w < 140 || b.h < 46)
            return {};
        auto& v = output ? log_ : transcript_;
        ui.fill(b, Palette::surface);
        auto [x, y, w, h] = b;
        int top = y, bottom = y + h;
        const bool wide = w >= 460;
        const int label = wide ? 124 : 66;
        bool copying = false;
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
            copying = w >= 360 && ui.button({x + w - 119, y + 1, 56, 24}, "Copy", v.selection != 0);
            if (ui.button({x + w - 61, y + 1, 59, 24}, "Clear"))
                output_.clear();
            top += 27;
        } else {
            bottom -= 28;
            ui.text({x + 3, bottom, 20, 26}, ">", Palette::heading, true, true);
            input(ui, {x + 24, bottom, w - 87, 26}, Command);
            if (ui.button({x + w - 60, bottom, 58, 26}, "Run")) {
                command = submit();
                focus_ = Command;
                visible_ = true;
            }
        }
        const int rows = (bottom - top) / 18;
        update(v, output, std::max(5, (w - label - 9) / 9), std::max(5, (w - 24) / 7));
        if (copying) copy(v, window);
        if (!rows)
            return command;
        auto maximum = std::max(0, int(v.rows.size()) - rows);
        v.offset = std::clamp(v.offset - ui.scroll({x, top, w, bottom - top}), 0, maximum);
        if (v.rows.empty())
            ui.text({x + 8, top, w - 16, 20}, output ? "No matching messages" : "Ready", Palette::muted);
        for (int i = 0; i < rows; ++i) {
            auto index = maximum - v.offset + i;
            if (index >= int(v.rows.size()))
                break;
            auto row = v.rows[index];
            const auto& l = output_.lines[row.id - v.first];
            Box area{x, top + i * 18, w - 5, 18};
            if (ui.click(area)) {
                v.selection = v.selection == l.id ? 0 : l.id;
                auto now = ticks();
                if (clicked_ == l.id && now - when_ < 500 && l.source == Output::Build) {
                    diagnostic_ = l.text;
                    clicked_ = 0;
                } else
                    clicked_ = l.id;
                when_ = now;
            }
            if (v.selection == l.id || ui.hover(area))
                ui.fill(area, v.selection == l.id ? Palette::accent : Palette::section);
            else if (l.heading)
                ui.fill(area, Palette::section);
            auto text = std::string_view(l.text).substr(row.start, row.end - row.start);
            if (l.tableColumns) {
                const int cell = std::clamp((w - 24) / int(l.tableColumns), 7, 9);
                ui.textWithFont({x + 10, area.y, w - 20, 18}, text, l.heading ? Palette::heading : Palette::text,
                                "ui/Code.fnt", cell * 36.f / 22);
                continue;
            }
            auto color = l.level == Output::Error      ? Palette::error
                         : l.level == Output::Warning  ? Palette::warning
                         : l.source == Output::Console ? Palette::heading
                                                       : Palette::text;
            if (row.start == 0) {
                if (wide) {
                    char stamp[24];
                    std::snprintf(stamp, sizeof(stamp), "%02llu:%02llu", l.time / 60000, l.time / 1000 % 60);
                    ui.text({x + 7, area.y, 51, 18}, stamp, Palette::muted);
                }
                ui.text({x + label - 60, area.y, 59, 18}, Output::names[l.source], color);
            }
            ui.text({x + label, area.y, w - label - 6, 18}, text, color, false, true);
        }
        if (maximum) {
            int size = std::max(6, rows * rows * 18 / int(v.rows.size()));
            ui.fill({x + w - 4, top + (rows * 18 - size) * (maximum - v.offset) / maximum, 3, size},
                    Palette::disabled);
        }
        return command;
    }
};
}
