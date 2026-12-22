#pragma once
#include "TextInput.hpp"
#include <charconv>

namespace Editor {
class CodeSearch {
    enum class Mode { Closed, Find, Replace, Line };
    Mode mode_{};
    CodeDocument find_, replacement_, line_;
    int left_[3]{};
    bool second_{};
    std::vector<std::size_t> hits_;
    unsigned revision_{};
    std::size_t origin_{};
    std::string query_;

    void refresh(const CodeDocument& d) {
        if (revision_ == d.history().head() && query_ == find_.text) return;
        revision_ = d.history().head();
        query_ = find_.text;
        hits_.clear();
        if (query_.empty()) return;
        for (auto at = d.text.find(query_); at != d.text.npos; at = d.text.find(query_, at + query_.size()))
            hits_.push_back(at);
    }
    void locate(CodeDocument& d, std::size_t at, bool back = false) {
        refresh(d);
        if (hits_.empty()) return;
        auto it = std::lower_bound(hits_.begin(), hits_.end(), at);
        if (back) it = std::prev(it == hits_.begin() ? hits_.end() : it);
        else if (it == hits_.end()) it = hits_.begin();
        d.move(*it);
        d.move(*it + query_.size(), true);
    }
    void step(CodeDocument& d, bool back) {
        locate(d, back ? std::min(d.cursor, d.anchor) : std::max(d.cursor, d.anchor), back);
    }
    void replace(CodeDocument& d, bool all) {
        refresh(d);
        if (hits_.empty()) return;
        if (!all) {
            if (d.selection() == query_) d.replace(replacement_.text);
            locate(d, d.cursor);
            return;
        }
        std::string result;
        auto first = hits_.front(), start = first;
        for (auto pos : hits_) {
            result.append(d.text, start, pos - start);
            result += replacement_.text;
            start = pos + query_.size();
        }
        d.move(first);
        d.move(start, true);
        d.replace(std::move(result));
        d.move(first + replacement_.text.size());
        refresh(d);
    }
    int number(const CodeDocument& d) const {
        int n{};
        auto end = line_.text.data() + line_.text.size();
        auto [last, err] = std::from_chars(line_.text.data(), end, n);
        return err == std::errc{} && last == end && n > 0 && n <= d.lineCount() ? n : 0;
    }
    void go(CodeDocument& d) {
        if (int n = number(d)) {
            d.move(d.lineStart(n - 1));
            close();
        }
    }
    static void select(CodeDocument& field) {
        field.move(0);
        field.move(field.text.size(), true);
    }

  public:
    std::string_view help() const {
        if (mode_ == Mode::Line) return "Line number   Enter Go";
        if (mode_ == Mode::Replace && second_) return "Enter Replace   Ctrl+Enter All";
        return "Enter Next   Shift+Enter Prev   Esc Close";
    }
    void close() {
        mode_ = Mode::Closed;
        second_ = false;
        revision_ = 0;
        query_.clear();
        hits_.clear();
    }
    bool active() const { return mode_ != Mode::Closed; }
    void open(CodeDocument& d, EditorCommand command) {
        d.choices.clear();
        origin_ = std::min(d.anchor, d.cursor);
        second_ = false;
        if (command == EditorCommand::GoToLine) {
            mode_ = Mode::Line;
            line_ = {};
            return;
        }
        mode_ = command == EditorCommand::Replace ? Mode::Replace : Mode::Find;
        if (std::max(d.cursor, d.anchor) - origin_ <= 4096 && d.cursor != d.anchor) {
            auto value = d.selection();
            if (!value.contains('\n') && !value.contains('\t')) {
                find_ = {};
                find_.text = std::move(value);
            }
        }
        select(find_);
        locate(d, origin_);
    }
    bool handle(CodeDocument& d, const TextInput::Input& event) {
        auto key = event.key.scancode;
        bool ctrl = event.key.mod & SDL_KMOD_CTRL, shift = event.key.mod & SDL_KMOD_SHIFT;
        auto command = EditorKeys::edit(event.key);
        if (command == EditorCommand::Find || command == EditorCommand::Replace || command == EditorCommand::GoToLine) {
            open(d, command);
            return true;
        }
        if (key == SDL_SCANCODE_F3 && mode_ != Mode::Line && !find_.text.empty()) {
            if (!active()) mode_ = Mode::Find;
            step(d, shift);
            return true;
        }
        if (!active() || (ctrl && key == SDL_SCANCODE_S)) return false;
        if (ctrl && (key == SDL_SCANCODE_Z || key == SDL_SCANCODE_Y)) {
            close();
            return false;
        }
        bool line = mode_ == Mode::Line;
        if (key == SDL_SCANCODE_ESCAPE) close();
        else if (key == SDL_SCANCODE_TAB && mode_ == Mode::Replace) {
            second_ = !second_;
            select(second_ ? replacement_ : find_);
        } else if (key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_KP_ENTER) {
            if (line) go(d);
            else if (second_) replace(d, ctrl);
            else step(d, shift);
        } else {
            auto& input = line ? line_ : second_ ? replacement_ : find_;
            if (!event.text.empty()) TextInput::insert(input, event.text, true);
            else TextInput::edit(input, event.key, true);
            if (!line && !second_ && find_.text != query_) {
                auto start = std::min(origin_, d.text.size());
                while (start && start < d.text.size() && (d.text[start] & 0xc0) == 0x80) --start;
                d.move(start);
                locate(d, d.cursor);
            }
        }
        return true;
    }
    int draw(Surface& ui, CodeDocument& d, int right, int top, bool& reveal) {
        if (!active()) return top;
        bool line = mode_ == Mode::Line, replacing = mode_ == Mode::Replace;
        const int x = right + 6, end = ui.width - 6;
        const int width = std::max(36, end - x - 132);
        if (!line) refresh(d);
        if (TextInput::field(ui, {x, top, width, 22}, line ? line_ : find_, left_[line ? 2 : 0], !second_,
                             line ? "Line" : "Find"))
            second_ = false;
        if (line) {
            ui.text({end - 129, top, 62, 22}, "1-" + std::to_string(d.lineCount()));
            if (ui.button({end - 66, top, 42, 22}, "Go", false, number(d))) {
                go(d);
                reveal = true;
            }
        } else {
            auto hit = std::lower_bound(hits_.begin(), hits_.end(), std::min(d.cursor, d.anchor));
            auto index = hit == hits_.end() ? 0 : hit - hits_.begin() + 1;
            ui.text({end - 129, top, 58, 22}, std::to_string(index) + "/" + std::to_string(hits_.size()),
                    hits_.empty() && !query_.empty() ? 0xff9688 : 0xbdbdbd, true);
            for (int i : {0, 1})
                if (ui.button({end - 70 + i * 24, top, 22, 22}, i ? ">" : "<", false, !hits_.empty())) {
                    step(d, !i);
                    reveal = true;
                }
        }
        if (ui.button({end - 22, top, 22, 22}, "x")) close();
        top += 25;
        if (replacing) {
            if (TextInput::field(ui, {x, top, width, 22}, replacement_, left_[1], second_, "Replace"))
                second_ = true;
            if (ui.button({end - 129, top, 76, 22}, "Replace", false, !hits_.empty())) {
                replace(d, false);
                reveal = true;
            }
            if (ui.button({end - 51, top, 51, 22}, "All", false, !hits_.empty())) {
                replace(d, true);
                reveal = true;
            }
            top += 25;
        }
        return top;
    }
    void highlight(Surface& ui, const CodeDocument& d, Box box, std::size_t pos, std::size_t stop,
                   int left) const {
        if (!active() || mode_ == Mode::Line || hits_.empty()) return;
        auto it = std::lower_bound(hits_.begin(), hits_.end(), pos);
        auto last = d.atColumn(pos, left + box.w / 9);
        for (; it != hits_.end() && *it < std::min(last, stop); ++it) {
            int a = std::max(0, d.column(*it) - left);
            int b = std::min(box.w / 9, d.column(*it + query_.size()) - left);
            if (b > a) ui.fill({box.x + a * 9, box.y, (b - a) * 9, box.h}, 0x695428);
        }
    }
};
}
