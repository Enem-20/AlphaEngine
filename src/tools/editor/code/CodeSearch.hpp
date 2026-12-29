#pragma once
#include "TextInput.hpp"
#include "SearchPattern.hpp"
#include <charconv>

namespace Editor {
class CodeSearch {
    enum class Mode { Closed, Find, Replace, Line };
    Mode mode_{};
    CodeDocument find_, replacement_, line_;
    int left_[3]{};
    bool second_{};
    std::vector<SearchSpan> hits_;
    std::optional<SearchPattern> pattern_;
    std::optional<SearchSpan> selected_;
    SearchOptions options_, cachedOptions_;
    unsigned revision_{};
    std::optional<unsigned> replacementRevision_;
    std::size_t origin_{};
    std::string query_, error_;
    bool capped_{};

    void refresh(const CodeDocument& d) {
        if (revision_ == d.history().head() && query_ == find_.text && cachedOptions_ == options_) return;
        revision_ = d.history().head();
        cachedOptions_ = options_;
        query_ = find_.text;
        error_.clear();
        hits_.clear();
        selected_.reset();
        capped_ = false;
        pattern_.reset();
        if (query_.empty()) return;
        auto pattern = SearchPattern::compile(query_, options_);
        if (!pattern) {
            error_ = pattern.error();
            return;
        }
        pattern_.emplace(std::move(*pattern));
        auto result = pattern_->scan(d.text, [&](SearchSpan span, auto) {
            hits_.push_back(span);
            capped_ = hits_.size() >= 20000;
            return !capped_;
        });
        if (!result) {
            error_ = result.error();
            hits_.clear();
        }
    }
    void locate(CodeDocument& d, std::size_t at, bool back = false, bool skipEmpty = false) {
        refresh(d);
        if (hits_.empty()) return;
        auto it = std::ranges::lower_bound(hits_, at, {}, &SearchSpan::begin);
        if (back) it = std::prev(it == hits_.begin() ? hits_.end() : it);
        else {
            if (skipEmpty && it != hits_.end() && it->begin == at && it->end == at) ++it;
            if (it == hits_.end()) it = hits_.begin();
        }
        selected_ = *it;
        d.move(it->begin);
        d.move(it->end, true);
    }
    void step(CodeDocument& d, bool back) {
        const bool empty = selected_ && selected_->begin == d.cursor && selected_->end == d.anchor;
        locate(d, back ? std::min(d.cursor, d.anchor) : std::max(d.cursor, d.anchor), back, empty);
    }
    void replace(CodeDocument& d, bool all) {
        if (!d.editable()) {
            error_ = d.readOnlyReason();
            return;
        }
        refresh(d);
        if (!pattern_ || hits_.empty()) return;
        const SearchSpan selection{std::min(d.cursor, d.anchor), std::max(d.cursor, d.anchor)};
        if (!all && !std::ranges::contains(hits_, selection)) {
            locate(d, d.cursor);
            return;
        }
        TextChange change;
        auto first = d.text.npos, inserted = std::size_t{};
        auto status = pattern_->scan(d.text, [&](SearchSpan span, std::string_view value) {
            if (!all && span != selection) return true;
            if (first == d.text.npos) {
                first = span.begin;
                inserted = value.size();
            }
            change.add(d.text, span.begin, span.end - span.begin, value);
            return all && change.after.size() + change.gaps <= SearchPattern::maxReplacementBytes;
        }, {}, replacement_.text);
        if (!status || change.after.size() + change.gaps > SearchPattern::maxReplacementBytes) {
            error_ = status ? "Replacement is too large" : status.error();
            return;
        }
        if (first == d.text.npos) return;
        const auto previous = d.history().head();
        d.commit(std::move(change), all ? "Replace all" : "Replace");
        if (previous != d.history().head()) replacementRevision_ = d.history().head();
        d.move(first + inserted);
        if (!all) locate(d, d.cursor, false, selection.begin == selection.end && replacement_.text.empty());
        refresh(d);
    }
    void findFromOrigin(CodeDocument& d) {
        auto start = std::min(origin_, d.text.size());
        while (start && start < d.text.size() && (d.text[start] & 0xc0) == 0x80) --start;
        locate(d, start);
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
        if (!error_.empty()) return error_;
        if (mode_ == Mode::Replace && second_) return "Enter Replace   Ctrl+Enter All";
        return "Enter Next   Shift+Enter Prev   Esc Close";
    }
    void close() {
        replacementRevision_.reset();
        mode_ = Mode::Closed;
        second_ = false;
        revision_ = 0;
        query_.clear();
        error_.clear();
        pattern_.reset();
        selected_.reset();
        hits_.clear();
    }
    bool active() const { return mode_ != Mode::Closed; }
    void open(CodeDocument& d, EditorCommand command) {
        replacementRevision_.reset();
        d.choices.clear();
        origin_ = std::min(d.anchor, d.cursor);
        const auto selection = SearchSpan{origin_, std::max(d.cursor, d.anchor)};
        const bool sameMatch = active() && selected_ == selection;
        second_ = false;
        if (command == EditorCommand::GoToLine) {
            mode_ = Mode::Line;
            line_ = {};
            return;
        }
        mode_ = command == EditorCommand::Replace ? Mode::Replace : Mode::Find;
        if (!sameMatch && selection.end - selection.begin <= 4096 && selection.begin != selection.end) {
            auto value = d.selection();
            if (!value.contains('\n') && !value.contains('\t')) {
                find_ = {};
                find_.text = std::move(value);
                options_.regex = false;
            }
        }
        select(find_);
        locate(d, origin_);
    }
    bool handle(CodeDocument& d, const TextInput::Input& event, Alpha::Engine::Window* window) {
        auto key = event.key.scancode;
        bool ctrl = event.key.mod & Alpha::Engine::KeyModifier::Control, shift = event.key.mod & Alpha::Engine::KeyModifier::Shift;
        auto command = EditorKeys::edit(key, event.key.mod);
        if (command == EditorCommand::Find || command == EditorCommand::Replace || command == EditorCommand::GoToLine) {
            open(d, command);
            return true;
        }
        if (key == Alpha::Engine::Key::F3 && mode_ != Mode::Line && !find_.text.empty()) {
            if (!active()) mode_ = Mode::Find;
            step(d, shift);
            return true;
        }
        if (!active() || (ctrl && key == Alpha::Engine::Key::S)) return false;
        // Only an immediately preceding Replace delegates undo to the document.
        if (command == EditorCommand::Undo && replacementRevision_ == d.history().head()) {
            close();
            return false;
        }
        replacementRevision_.reset();
        bool line = mode_ == Mode::Line;
        const bool alt = event.key.mod & Alpha::Engine::KeyModifier::Alt;
        if (key == Alpha::Engine::Key::Escape) close();
        else if (!line && alt && (key == Alpha::Engine::Key::R || key == Alpha::Engine::Key::C || key == Alpha::Engine::Key::W)) {
            if (key == Alpha::Engine::Key::R) options_.regex = !options_.regex;
            else if (key == Alpha::Engine::Key::C) options_.matchCase = !options_.matchCase;
            else options_.wholeWord = !options_.wholeWord;
            findFromOrigin(d);
        } else if (key == Alpha::Engine::Key::Tab && mode_ == Mode::Replace) {
            second_ = !second_;
            select(second_ ? replacement_ : find_);
        } else if (key == Alpha::Engine::Key::Enter || key == Alpha::Engine::Key::NumpadEnter) {
            if (line) go(d);
            else if (second_) replace(d, ctrl);
            else step(d, shift);
        } else {
            auto& input = line ? line_ : second_ ? replacement_ : find_;
            if (!event.text.empty()) TextInput::insert(input, event.text, true);
            else (void)TextInput::edit(input, event.key, window, true);
            if (!line && !second_ && find_.text != query_) findFromOrigin(d);
            else if (second_) error_.clear();
        }
        return true;
    }
    int draw(Surface& ui, CodeDocument& d, int right, int top, bool& reveal) {
        if (!active()) return top;
        bool line = mode_ == Mode::Line, replacing = mode_ == Mode::Replace;
        const int x = right + 6, end = ui.width - 6;
        const int width = std::max(36, end - x - (line ? 132 : 211));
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
            bool changed = false;
            if (ui.button({end - 209, top, 24, 22}, ".*", options_.regex)) {
                options_.regex = !options_.regex;
                changed = true;
            }
            if (ui.button({end - 183, top, 24, 22}, "Aa", options_.matchCase)) {
                options_.matchCase = !options_.matchCase;
                changed = true;
            }
            if (ui.button({end - 157, top, 24, 22}, "Ab", options_.wholeWord)) {
                options_.wholeWord = !options_.wholeWord;
                changed = true;
            }
            if (changed) {
                findFromOrigin(d);
                reveal = true;
            }
            const auto hit = std::ranges::lower_bound(hits_, std::min(d.cursor, d.anchor), {}, &SearchSpan::begin);
            const auto index = hit == hits_.end() ? 0 : hit - hits_.begin() + 1;
            ui.text({end - 129, top, 58, 22},
                    std::to_string(index) + "/" + std::to_string(hits_.size()) + (capped_ ? "+" : ""),
                    hits_.empty() && !query_.empty() ? Palette::error : Palette::secondary, true);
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
        auto it = std::ranges::lower_bound(hits_, pos, {}, &SearchSpan::begin);
        if (it != hits_.begin() && std::prev(it)->end > pos) --it;
        const auto last = d.atColumn(d.begin(pos), left + box.w / 9);
        for (; it != hits_.end() && it->begin <= std::min(last, stop); ++it) {
            if (it->end < pos) continue;
            const int a = std::max(0, d.column(std::max(pos, it->begin)) - left);
            const int b = std::min(box.w / 9, d.column(std::min(stop, it->end)) - left);
            if (b > a) ui.fill({box.x + a * 9, box.y, (b - a) * 9, box.h}, Palette::match);
            else if (it->begin == it->end && a < box.w / 9)
                ui.fill({box.x + a * 9, box.y, 2, box.h}, Palette::match);
        }
    }
};
}
