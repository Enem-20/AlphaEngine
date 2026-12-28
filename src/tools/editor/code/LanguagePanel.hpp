#pragma once
#include "CodeServices.hpp"
#include "SymbolNavigation.hpp"
#include "TextInput.hpp"

namespace Editor {
class LanguagePanel {
    using Key = Alpha::Engine::Key;
    std::optional<CodeDocument> name_;
    std::vector<LspLocation> results_;
    std::vector<CodeFix> fixes_;
    int selected_{};
    unsigned revision_{};
    std::size_t cursor_{};
    bool submitted_{}, indexed_{};
    std::string original_, requested_, message_;
    int first_{}, left_{};
    static bool identifier(std::string_view name) {
        return !name.empty() && name.size() <= 256 && !std::isdigit(static_cast<unsigned char>(name.front())) &&
               std::ranges::all_of(name, [](unsigned char c) { return c >= 128 || CodeDocument::word(char(c)); });
    }
    void submit() {
        if (!identifier(name_->text) || original_ == name_->text) return;
        requested_ = name_->text;
        submitted_ = true;
        name_.reset();
    }
    void validate(const CodeDocument& d) {
        if ((name_ || submitted_ || !fixes_.empty()) && (d.history().head() != revision_ || d.cursor != cursor_)) clear();
    }

  public:
    void clear() {
        name_.reset();
        submitted_ = indexed_ = false;
        fixes_.clear();
        results_.clear();
        message_.clear();
        first_ = 0;
    }
    void message(std::string value) {
        clear();
        message_ = std::move(value);
    }
    void locations(std::vector<LspLocation> targets) {
        clear();
        results_ = std::move(targets);
    }
    bool hasLocations() const { return !results_.empty(); }
    void mergeLocations(std::vector<LspLocation> targets) {
        SymbolNavigation::merge(results_, std::move(targets));
    }
    const std::string& original() const { return original_; }
    const std::string& requested() const { return requested_; }
    bool indexed() const { return indexed_; }
    bool pendingRename() const { return submitted_ && fixes_.empty(); }
    bool takeRename() { return fixes_.empty() && std::exchange(submitted_, false); }
    std::optional<CodeFix> takeFix() {
        if (!submitted_ || fixes_.empty()) return {};
        auto result = std::move(fixes_[selected_]);
        clear();
        return result;
    }
    void fixes(const CodeDocument& d, std::vector<CodeFix> choices) {
        clear();
        if (choices.empty()) return message("No edit-based quick fixes here");
        revision_ = d.history().head();
        cursor_ = d.cursor;
        selected_ = 0;
        fixes_ = std::move(choices);
    }
    void rename(const CodeDocument& d, std::string_view symbol = {}) {
        clear();
        revision_ = d.history().head();
        cursor_ = d.cursor;
        indexed_ = !symbol.empty();
        original_ = indexed_ ? std::string(symbol) : CodeServices::symbol(d);
        if (!indexed_ && !identifier(original_)) return message("Place the cursor on a symbol");
        auto& field = name_.emplace();
        field.text = original_;
        field.move(original_.size(), true);
        left_ = 0;
    }
    bool input(const TextInput::Input& event, Alpha::Engine::Window* window, const CodeDocument& d) {
        validate(d);
        auto key = event.key.scancode;
        if (key == Key::Escape) {
            bool visible = name_ || !results_.empty() || !message_.empty() || !fixes_.empty();
            clear();
            return visible;
        }
        if (!fixes_.empty()) {
            if (key == Key::Enter || key == Key::NumpadEnter) submitted_ = true;
            else if (key == Key::Up || key == Key::Down) {
                const int size = int(fixes_.size());
                selected_ = (selected_ + (key == Key::Down ? 1 : size - 1)) % size;
                first_ = selected_;
            } else {
                clear();
                return false;
            }
            return true;
        }
        if (!name_) return false;
        if (key == Key::Enter || key == Key::NumpadEnter)
            submit();
        else if (!event.text.empty())
            TextInput::insert(*name_, event.text, true);
        else
            (void)TextInput::edit(*name_, event.key, window, true);
        return true;
    }
    void draw(Surface& ui, int right, int& top, const CodeDocument& d, CodeServices& service,
              std::optional<LspLocation>& jump, bool indexing = false) {
        validate(d);
        int x = right + 6, w = ui.width - x - 6;
        if (w <= 120) return;
        if (!fixes_.empty()) {
            ui.text({x, top, w - 28, 22}, "Quick fixes", Palette::heading);
            if (ui.button({x + w - 25, top, 25, 22}, "X")) return clear();
            top += 25;
            const int count = int(fixes_.size());
            const int rows = std::min(count, std::clamp((ui.height - top - 155) / 22, 1, 5));
            first_ = std::clamp(first_ + ui.scroll({x, top, w, rows * 22}), 0, count - rows);
            for (int i = first_; i < first_ + rows; ++i) {
                if (ui.button({x, top, w, 21}, fixes_[i].title, selected_ == i)) {
                    selected_ = i;
                    submitted_ = true;
                }
                top += 22;
            }
            return;
        }
        if (name_) {
            TextInput::field(ui, {x, top, w - 108, 22}, *name_, left_, true, "New symbol name");
            if (!identifier(name_->text)) ui.outline({x, top, w - 108, 22}, Palette::error);
            if (ui.button({x + w - 105, top, 77, 22}, "Rename", false,
                          identifier(name_->text) && name_->text != original_))
                submit();
            if (ui.button({x + w - 25, top, 25, 22}, "X")) clear();
            top += 25;
            return;
        }
        if (indexing || service.waiting() || pendingRename()) {
            ui.text({x, top, w - 28, 22}, "Searching...  Esc to cancel", Palette::heading);
            top += 25;
        }
        if (results_.empty() && message_.empty()) return;
        if (!message_.empty()) {
            ui.text({x, top, w - 28, 22}, message_, Palette::heading);
            if (ui.button({x + w - 25, top, 25, 22}, "X")) clear();
            top += 25;
            return;
        }
        const int count = int(results_.size());
        ui.text({x, top, w - 28, 22}, std::to_string(count) + " locations", Palette::heading);
        bool close = ui.button({x + w - 25, top, 25, 22}, "X");
        top += 25;
        if (close) {
            service.cancel();
            return clear();
        }
        int rows = std::min(count, std::clamp((ui.height - top - 155) / 22, 1, 6));
        first_ = std::clamp(first_ + ui.scroll({x, top, w, rows * 22}), 0, count - rows);
        for (int i = first_; i < first_ + rows; ++i) {
            const auto& range = results_[i].range;
            auto title =
                std::to_string(range.start.line + 1) + ":" + std::to_string(range.start.character + 1) + "  ";
            title += results_[i].path.lexically_relative(project.root).generic_string();
            Box row{x, top, w, 21};
            if (ui.hover(row)) ui.fill(row, Palette::accent);
            ui.text({x + 4, top, w - 8, 21}, title);
            if (ui.click(row)) jump = results_[i];
            top += 22;
        }
    }
};
}
