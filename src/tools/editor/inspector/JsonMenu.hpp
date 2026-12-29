#pragma once

#include "JsonMenuData.hpp"
#include "DropdownList.hpp"
#include "Surface.hpp"
#include "TextInput.hpp"

namespace Editor {
class JsonMenu {
    using Kind = JsonMenuData::Kind;
    using Choices = JsonMenuData::Choices;
    using Item = JsonMenuData::Item;
    struct Row {
        int item, y, height;
    };
    JsonMenuData data_;
    std::vector<Row> rows_;
    CodeDocument draft_;
    std::filesystem::path path_;
    unsigned revision_{};
    int selected_{-1}, focus_{-1}, popup_{-1}, scroll_{}, total_{}, width_{};
    DropdownList options_;
    bool confirmOption_{};
    bool reveal_{}, startEditing_{};
    int previous_{-1};
    std::vector<JsonSource::Range> editLines_;
    std::string issue_;

    static int indent(const Item& item, int w) { return std::min(item.depth * 14, w / 5); }
    static int split(const Item& item, int w) {
        return std::min(w / 2, std::max(98, indent(item, w) + int(item.title.size()) * 7 + 33));
    }
    static std::size_t advance(std::string_view s, std::size_t p, int count) {
        while (p < s.size() && count-- > 0) {
            ++p;
            while (p < s.size() && (static_cast<unsigned char>(s[p]) & 192) == 128)
                ++p;
        }
        return p;
    }
    static std::string line(std::string_view text, int cols) {
        auto n = std::min(advance(text, 0, std::max(1, cols)), text.find_first_of("\r\n"));
        return std::string(text.substr(0, n)) + (n < text.size() ? "…" : "");
    }
    static unsigned color(const Item& item) {
        if (item.kind == Kind::Number) return Palette::codeNumber;
        return item.kind == Kind::Null ? Palette::codeKeyword : Palette::text;
    }
    void layout(int width) {
        rows_.clear();
        total_ = 0;
        width_ = width;
        for (int i = 0; i < int(data_.items.size());) {
            auto& item = data_.items[i];
            if (item.depth >= 0) {
                int height = 28;
                if (item.kind == Kind::String && item.choices == Choices::None &&
                    (advance(item.text, 0, (width - split(item, width) - 24) / 9) < item.text.size() ||
                     item.text.contains('\n'))) {
                    int cols = std::max(4, (width - indent(item, width) - 36) / 9);
                    height = 53;
                    std::size_t start = 0;
                    for (int line = 1; line < 5; ++line) {
                        auto end = advance(item.text, start, cols);
                        auto nl = std::string_view(item.text).substr(start, end - start).find('\n');
                        if (nl != std::string_view::npos) end = start + nl + 1;
                        if (end == item.text.size()) break;
                        height += 20;
                        start = end;
                    }
                }
                rows_.push_back({i, total_, height});
                total_ += height;
            }
            i = item.kind == Kind::Group && !item.open ? item.end : i + 1;
        }
    }
    void refresh(CodeDocument& doc, int w) {
        if (path_ != doc.path || revision_ != doc.history().head()) {
            bool same = path_ == doc.path;
            if (!same) {
                scroll_ = 0;
                selected_ = -1;
            }
            cancel();
            data_.load(doc.text, same);
            path_ = doc.path;
            revision_ = doc.history().head();
            width_ = 0;
        }
        if (reveal_) {
            selected_ = data_.reveal(doc.cursor);
            if (startEditing_ && selected_ >= 0 && doc.editable()) {
                auto& field = data_.items[selected_];
                if (field.kind == Kind::String && field.choices == Choices::None) begin(selected_);
            }
            startEditing_ = false;
            width_ = 0;
        }
        if (width_ != w) layout(w);
    }
    void begin(int i) {
        focus_ = selected_ = i;
        draft_ = {};
        draft_.text = data_.items[i].text;
        draft_.move(draft_.text.size(), true);
        issue_.clear();
    }
    void editBox(Surface& ui, Box box) {
        auto& d = draft_;
        int cols = std::max(1, (box.w - 15) / 9);
        int rows = std::max(1, box.h / 20);
        auto first = d.begin(d.cursor);
        int column = d.column(d.cursor);
        int skip = std::max(0, (column - 1) / cols - rows + 1);
        int remaining = rows - 1 - std::max(0, column - 1) / cols;
        while (remaining > 0 && first > 0) {
            auto last = first - 1;
            first = d.begin(last);
            remaining -= 1 + std::max(0, d.column(last) - 1) / cols;
            skip = std::max(0, -remaining);
        }
        auto from = d.atColumn(first, skip * cols);
        auto [a, b] = std::minmax(d.anchor, d.cursor);
        editLines_.clear();
        for (int row = 0; row < rows; ++row) {
            auto to = d.atColumn(from, cols);
            editLines_.push_back({from, to});
            int y = box.y + row * 20;
            int start = d.column(from);
            auto x = [&](std::size_t pos) { return box.x + 6 + (d.column(pos) - start) * 9; };
            if (a < to && b > from) {
                int left = x(std::max(a, from));
                ui.fill({left, y + 2, x(std::min(b, to)) - left, 19}, Palette::selection);
            }
            ui.text({box.x + 6, y, box.w - 10, 23}, std::string_view(d.text).substr(from, to - from),
                    Palette::text, false, true);
            if ((from < d.cursor || (from == d.cursor && !start)) && d.cursor <= to)
                ui.fill({x(d.cursor), y + 3, 1, 17}, Palette::text);
            if (to == d.text.size()) break;
            from = to + (d.text[to] == '\n');
        }
    }
    void options(Surface& ui, CodeDocument& doc, Box box, Box panel) {
        auto& field = data_.items[popup_];
        const auto& list = data_.choices(field);
        int nullable = field.choices == Choices::Next;
        int count = int(list.size()) + nullable;
        int below = panel.y + panel.h - box.y - box.h;
        int above = box.y - panel.y;
        int rows = std::min({count, 9, std::max(1, std::max(above, below) / 24)});
        int y = below >= rows * 24 ? box.y + box.h : box.y - rows * 24;
        Box area{box.x, y, box.w, rows * 24};
        const Box content = options_.draw(ui, area, rows, count);
        const bool confirm = confirmOption_;
        confirmOption_ = false;
        for (int n = 0; n < rows; ++n) {
            int index = options_.first() + n;
            bool clear = index < nullable;
            auto& value = clear ? empty_ : list[index - nullable];
            Box b{box.x, y + 24 * n, content.w, 24};
            bool current = clear ? field.kind == Kind::Null : field.text == value;
            const bool highlighted = options_.highlighted() == index;
            ui.fill(b, highlighted ? Palette::hover : current ? Palette::accent : Palette::button);
            ui.text({b.x + 6, b.y, b.w - 18, 24}, clear ? "End" : line(value, (b.w - 23) / 8));
            if (ui.click(b) || (confirm && highlighted)) {
                apply(doc, popup_, value, clear);
                return;
            }
        }
        ui.outline(area, Palette::border);
        if (ui.mouse.pressed && !options_.dragging()) popup_ = -1;
    }
    static inline const std::string empty_;
    bool apply(CodeDocument& doc, int i, const std::string& text, bool clear = false) {
        if (!doc.editable()) {
            issue_ = doc.readOnlyReason();
            return false;
        }
        auto status = JsonMenuData::assign(doc, data_.items[i], text, clear);
        if (!status) {
            issue_ = status.error();
            return false;
        }
        selected_ = i;
        cancel();
        return true;
    }

  public:
    static Status check() {
        CodeDocument doc;
        doc.path = "menu.json";
        const std::string source = R"({"k\"ey" : ["text", -12.5e-3, true, false, null]})";
        doc.text = source;
        JsonMenu menu;
        doc.move(source.find("text"));
        menu.reveal(true);
        menu.refresh(doc, 460);
        if (!menu.editing() || menu.data_.items[menu.data_.items[menu.focus_].parent].key != "k\"ey")
            return fail("Menu selection failed");
        menu.input(doc, {{}, "Привет \"мир\"\\\nстрока"});
        if (!menu.finish(doc) ||
            doc.text != R"({"k\"ey" : ["Привет \"мир\"\\\nстрока", -12.5e-3, true, false, null]})")
            return fail("Menu string escaping failed");
        auto changed = doc.text;
        doc.undo();
        if (doc.text != source) return fail("Menu undo failed");
        doc.undo(true);
        if (doc.text != changed) return fail("Menu redo failed");
        menu.refresh(doc, 460);
        auto number = menu.data_.reveal(doc.text.find("-12"));
        if (number < 0) return fail("Missing menu number");
        menu.begin(number);
        menu.input(doc, {{}, "-"});
        if (menu.finish(doc) || doc.text != changed) return fail("Invalid number accepted");
        menu.input(doc, {{}, "20"});
        if (!menu.finish(doc) || !doc.text.contains("-20,")) return fail("Menu number edit failed");
        menu.refresh(doc, 460);
        auto flag = menu.data_.reveal(doc.text.find("true"));
        if (flag < 0 || !menu.apply(doc, flag, "false") || !doc.text.contains("false, false"))
            return fail("Menu boolean edit failed");
        CodeDocument graph;
        graph.path = "dialogue.json";
        graph.text = R"({"characters":[{"id":"v"}],"nodes":[{"id":"a","nextId":null},{"id":"b"}]})";
        menu.refresh(graph, 460);
        auto next = menu.data_.reveal(graph.text.find("null"));
        if (next < 0 || menu.data_.choices(menu.data_.items[next]).size() != 2 ||
            !menu.apply(graph, next, "b") || !graph.text.contains(R"("nextId":"b")"))
            return fail("Cannot set transition from menu");
        menu.refresh(graph, 460);
        if (!menu.apply(graph, next, "", true) || !graph.text.contains(R"("nextId":null)"))
            return fail("Cannot clear transition from menu");
        menu.data_.load("{", false);
        if (menu.data_.error.empty() || !menu.data_.items.empty()) return fail("Invalid JSON menu");
        return {};
    }
    void cancel() {
        focus_ = popup_ = -1;
        issue_.clear();
    }
    bool editing() const { return focus_ >= 0; }
    bool dirty() const { return editing() && draft_.text != data_.items[focus_].text; }
    void reveal(bool edit = false) {
        cancel();
        reveal_ = true;
        startEditing_ = edit;
    }
    bool press(CodeDocument& doc) {
        previous_ = focus_;
        return finish(doc);
    }
    bool finish(CodeDocument& doc) {
        if (!dirty()) {
            focus_ = -1;
            return true;
        }
        return apply(doc, focus_, draft_.text);
    }
    void input(CodeDocument& doc, const TextInput::Input& event, Alpha::Engine::Window* window = nullptr) {
        auto code = event.key.scancode;
        if (code == Alpha::Engine::Key::Escape) {
            cancel();
            return;
        }
        if (!doc.editable()) return;
        if (popup_ >= 0) {
            options_.key(code);
            if (code == Alpha::Engine::Key::Enter || code == Alpha::Engine::Key::NumpadEnter) confirmOption_ = true;
            return;
        }
        if (!editing()) return;
        editLines_.clear();
        if (code == Alpha::Engine::Key::Up || code == Alpha::Engine::Key::Down) {
            draft_.vertical(code == Alpha::Engine::Key::Up ? -1 : 1, event.key.mod & Alpha::Engine::KeyModifier::Shift);
            return;
        }
        if (code == Alpha::Engine::Key::Enter && (event.key.mod & Alpha::Engine::KeyModifier::Shift) &&
            data_.items[focus_].kind == Kind::String) {
            draft_.replace("\n");
            return;
        }
        if (code == Alpha::Engine::Key::Enter || code == Alpha::Engine::Key::NumpadEnter || code == Alpha::Engine::Key::Tab) {
            finish(doc);
            return;
        }
        issue_.clear();
        bool single = data_.items[focus_].kind != Kind::String;
        if (!event.text.empty())
            TextInput::insert(draft_, event.text, single);
        else
            (void)TextInput::edit(draft_, event.key, window, single);
    }
    void draw(Surface& ui, CodeDocument& doc, Box area, std::string_view status) {
        refresh(doc, area.w);
        ui.fill(area, Palette::surface);
        if (!data_.error.empty()) {
            ui.text({area.x + 10, area.y + 6, area.w - 20, 24},
                    "Invalid JSON. Switch to JSON to fix the source.", Palette::error);
            ui.text({area.x + 10, area.y + 34, area.w - 20, 24}, data_.error, Palette::error);
            return;
        }
        if (reveal_) {
            auto found = std::ranges::find(rows_, selected_, &Row::item);
            if (found != rows_.end()) scroll_ = found->y - area.h / 4;
            reveal_ = false;
        }
        const bool writable = doc.editable();
        if (!writable) popup_ = -1;
        bool modal = popup_ >= 0;
        if (!modal) scroll_ += ui.scroll(area) * 24;
        scroll_ = std::clamp(scroll_, 0, std::max(0, total_ - area.h));
        Box dropdown{};
        auto first = std::ranges::lower_bound(rows_, scroll_, {}, &Row::y);
        for (auto it = first; it != rows_.end() && it->y + it->height <= scroll_ + area.h; ++it) {
            int i = it->item;
            auto& field = data_.items[i];
            int y = area.y + it->y - scroll_;
            int x = area.x + indent(field, area.w);
            int right = area.x + area.w - 9;
            Box row{area.x, y, area.w - 6, it->height - 1};
            bool click = !modal && ui.click(row);
            if (field.kind == Kind::Group) {
                ui.fill(row, ui.hover(row) ? Palette::hover : field.depth == 0 ? Palette::button : Palette::panel);
                ui.text({x + 7, y, 16, row.h}, field.open ? "-" : "+", Palette::secondary, true);
                ui.text({x + 28, y, right - x - 62, row.h}, line(field.title, (right - x - 65) / 8),
                        Palette::text);
                ui.text({right - 36, y, 33, row.h}, field.text, Palette::muted, true);
                if (click) {
                    field.open = !field.open;
                    width_ = 0;
                }
                continue;
            }
            click &= writable;
            bool active = i == focus_;
            ui.fill(row, i == selected_ ? Palette::selection : ui.hover(row) ? Palette::section : Palette::panel);
            int splitX = area.x + split(field, area.w);
            bool wide = it->height > 28;
            ui.text({x + 12, y, wide ? right - x - 14 : splitX - x - 14, 26},
                    line(field.title, ((wide ? right : splitX) - x - 15) / 8),
                    i == selected_ ? Palette::heading : Palette::secondary);
            int left = wide ? x + 12 : splitX;
            Box value{left, y + (wide ? 25 : 2), right - left, it->height - (wide ? 30 : 5)};
            if (field.kind == Kind::Boolean) {
                bool on = field.text == "true";
                Box toggle{left, y + 5, 17, 17};
                ui.fill(toggle, on ? Palette::accent : Palette::field);
                ui.outline(toggle, Palette::border);
                if (on) ui.text(toggle, "x", Palette::text, true);
                ui.text({left + 24, y, value.w - 27, 26}, on ? "True" : "False", Palette::text);
                if (click) {
                    apply(doc, i, on ? "false" : "true");
                    return;
                }
                continue;
            }
            bool combo = !data_.choices(field).empty();
            if (writable && !combo && popup_ < 0) ui.cursor(value, CursorShape::Text);
            ui.fill(value, Palette::field);
            ui.outline(value, active ? (issue_.empty() ? Palette::focus : Palette::error) : Palette::border);
            if (combo) {
                ui.text({right - 23, value.y, 22, 23}, "v", Palette::secondary, true);
                if (i == popup_) dropdown = value;
            }
            if (active)
                editBox(ui, value);
            else if (wide) {
                ui.text({value.x + 6, value.y, value.w - 12, value.h}, field.text, color(field), false, true);
            } else {
                auto label = field.kind == Kind::Null && field.choices == Choices::Next
                                 ? "End"
                                 : line(field.text, combo ? (value.w - 37) / 8 : (value.w - 15) / MonoFont::advance);
                ui.text({left + 6, value.y, value.w - (combo ? 30 : 9), 23}, label, color(field), false, !combo);
            }
            if (click) {
                doc.move(field.range.begin);
                selected_ = i;
                if (combo) {
                    popup_ = i;
                    confirmOption_ = false;
                    const auto& list = data_.choices(field);
                    auto found = std::ranges::find(list, field.text);
                    options_.open(found == list.end() || field.kind == Kind::Null ? 0 :
                                  int(found - list.begin()) + int(field.choices == Choices::Next));
                } else {
                    begin(i);
                    if (previous_ == i && ui.hover(value) && !editLines_.empty()) {
                        int column = std::max(0, (int(ui.mouse.x) - value.x - 2) / 9);
                        int row = std::clamp((int(ui.mouse.y) - value.y) / 20, 0, int(editLines_.size()) - 1);
                        auto range = editLines_[row];
                        if (range.end <= draft_.text.size())
                            draft_.move(std::min(range.end, draft_.atColumn(range.begin, column)));
                    }
                }
            }
        }
        if (total_ > area.h) {
            int h = std::max(14, area.h * area.h / total_);
            ui.fill({area.x + area.w - 5, area.y + (area.h - h) * scroll_ / (total_ - area.h), 4, h},
                    Palette::muted);
        }
        if (modal && dropdown.w > 0)
            options(ui, doc, dropdown, area);
        else if (modal)
            popup_ = -1;
        auto help = issue_.empty()
                        ? (editing() ? std::string_view("Enter   Apply       Esc   Cancel")
                                     : (status.starts_with("Ctrl + Space")
                                            ? std::string_view("Click a field to edit      Ctrl + S   Save")
                                            : status))
                        : std::string_view(issue_);
        ui.text({area.x + 9, area.y + area.h, area.w - 14, 23}, help, issue_.empty() ? Palette::secondary : Palette::error);
    }
};
}
