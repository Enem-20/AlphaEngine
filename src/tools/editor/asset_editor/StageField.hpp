#pragma once
#include "TextInput.hpp"
#include "DropdownButton.hpp"
#include "InspectorNumber.hpp"
#include "FieldError.hpp"
#include <charconv>
#include <functional>

namespace Editor {
class StageField {
  public:
    using Options = std::vector<std::pair<std::string, std::string>>;
    enum class Type { Text, Flag, Color, Number };
    using Preview = std::function<Status(std::string)>;
    using Check = std::function<Status(std::string_view)>;
    struct Actions {
        std::function<Status(std::string)> apply;
        Preview preview;
        Check check{};
        InspectorNumber motion{};
    };

  private:
    Dropdown menu_;
    DropdownButton selector_;
    std::function<void(int)> select_;
    Options options_;
    std::vector<std::string_view> labels_;
    std::string menuLabel_;
    int selected_{}, highlighted_{};
    Preview preview_;
    Check check_;
    InspectorMotion motion_;
    double speed_{1};
    bool sliding_{}, moved_{};
    void restore() {
        if (preview_ && (moved_ || highlighted_ != selected_)) (void)preview_(original_);
        preview_ = {};
        sliding_ = moved_ = false;
    }
    CodeDocument input_;
    int left_{};
    Box box_{}, visible_{};
    std::string key_, original_;
    std::function<Status(std::string)> apply_;
    bool valid() {
        if (check_ && input_.text != original_) {
            if (auto status = check_(input_.text); !status) {
                error = std::move(status).error();
                return false;
            }
        }
        error.clear();
        return true;
    }

  public:
    static Options palette(std::string_view value) {
        auto alpha = value.size() == 9 ? std::string(value.substr(7)) : std::string{};
        return {{"White", "#ffffff" + alpha},  {"Black", "#000000" + alpha},
                {"Gray", "#808080" + alpha},   {"Red", "#ff0000" + alpha},
                {"Green", "#00ff00" + alpha},  {"Blue", "#0000ff" + alpha},
                {"Yellow", "#ffff00" + alpha}, {"Cyan", "#00ffff" + alpha},
                {"Magenta", "#ff00ff" + alpha}};
    }
    void openMenu(Surface& ui, Box box, std::string_view value, Options items, auto apply, Preview preview = {}) {
        if (active()) return;
        error.clear();
        visible_ = ui.visible(box);
        selected_ = -1;
        for (int i = 0; i < int(items.size()); ++i)
            if (items[i].second == value) selected_ = i;
        original_ = value;
        highlighted_ = selected_;
        preview_ = std::move(preview);
        menu_.open(ui.absolute(box), std::max(0, selected_));
        options_ = std::move(items);
        apply_ = std::move(apply);
    }
    void openPalette(Surface& ui, Box box, std::string_view value, auto apply) {
        openMenu(ui, box, value, palette(value), std::move(apply));
    }
    void modifiers(Window* window) { speed_ = InspectorMotion::speed(window); }
    std::string error;
    void drawError(Surface& ui, int labelLeft) {
        if (choosing()) return;
        auto anchor = std::exchange(visible_, {});
        if (!error.empty() && anchor.w > 0 && anchor.h > 0) FieldError::draw(ui, anchor, error, labelLeft);
    }
    void selector(Surface& ui, Box box, std::string_view key, std::span<const std::string_view> choices, int current, auto apply,
                  std::string_view caption = {}) {
        const auto visible = ui.visible(box);
        if (selector_.active() && key != key_) {
            DropdownButton inactive;
            inactive.button(ui,box,choices,current,caption,false,false);
            return;
        }
        selector_.button(ui, box, choices, current, caption, false, !apply_ && visible.w && visible.h);
        if (selector_.active()) {
            if (!select_) {
                key_ = key;
                select_ = std::move(apply);
            }
        } else {
            select_ = {};
            selector_.beginFrame();
        }
    }
    bool choosing() const { return menu_.active() || selector_.active(); }
    void choices(Surface& ui, Window* window) {
        if (selector_.active()) {
            int next = selector_.draw(ui, window);
            selector_.beginFrame();
            if (!selector_.active()) {
                auto apply = std::exchange(select_, {});
                if (next >= 0) apply(next);
            }
            return;
        }
        labels_.clear();
        labels_.reserve(options_.size());
        for (auto& [label, value] : options_)
            labels_.push_back(label);
        int next = menu_.draw(ui, labels_, selected_, window);
        if (menu_.active() && preview_ && highlighted_ != menu_.highlighted()) {
            highlighted_ = menu_.highlighted();
            auto status = preview_(options_[highlighted_].second);
            error = status ? "" : status.error();
        }
        if (!menu_.active()) {
            auto apply = std::move(apply_);
            apply_ = {};
            if (next >= 0 && next != selected_) {
                auto status = apply(options_[next].second);
                if (!status) restore();
                error = status ? "" : status.error();
            } else {
                restore();
                error.clear();
            }
            preview_ = {};
            options_.clear();
        }
    }
    bool inside(const auto& mouse) const { return box_.contains(mouse.x, mouse.y); }
    bool active() const { return bool(apply_) || selector_.active(); }
    bool cancel() {
        if (!active()) return false;
        selector_.close();
        selector_.beginFrame();
        select_ = {};
        menu_.close();
        restore();
        apply_ = {};
        check_ = {};
        error.clear();
        return true;
    }
    bool finish() {
        if (!active()) return true;
        if (choosing()) return cancel();
        if (sliding_) {
            sliding_ = false;
            input_.anchor = 0;
            input_.move(input_.text.size(), true);
        }
        if (!valid()) return false;
        if (original_ != input_.text) {
            if (auto result = apply_(input_.text); !result) {
                error = result.error();
                return false;
            }
            preview_ = {};
        }
        return cancel();
    }
    void handle(const auto& events, auto* window) {
        using Alpha::Engine::Key;
        const auto before = input_.history().head();
        for (auto& e : events) {
            if (e.key.scancode == Key::Escape) {
                cancel();
                return;
            }
            if (sliding_ || choosing()) continue;
            if (e.key.scancode == Key::Enter || e.key.scancode == Key::NumpadEnter) {
                finish();
                return;
            }
            if (!e.text.empty())
                TextInput::insert(input_, e.text, true);
            else if (auto result = TextInput::edit(input_, e.key, window, true); !result)
                error = result.error();
        }
        if (active() && before != input_.history().head()) valid();
    }
    template<class PreviewFn = std::nullptr_t, class CheckFn = std::nullptr_t>
    void draw(Surface& ui, Box b, std::string_view label, std::string_view value, auto apply, Type type = Type::Text,
              const Options& options = {}, bool showLabel = true, PreviewFn preview = nullptr, CheckFn check = nullptr,
              InspectorNumber motion = {}) {
        drawBound(ui, b, label, value, [&] { return Actions{std::move(apply), std::move(preview), std::move(check), motion}; },
                  type, options, showLabel);
    }
    void drawBound(Surface& ui, Box b, std::string_view label, std::string_view value, auto bind, Type type,
                   const Options& options, bool showLabel = true) {
        int width = showLabel ? std::min(115, b.w / 2) : 0;
        if (showLabel) ui.text({b.x, b.y, width, b.h}, label, Palette::muted);
        b.x += width;
        b.w -= width;
        if (type == Type::Flag) {
            bool enabled = value == "true";
            if (ui.button(b, enabled ? "On" : "Off", enabled, !active())) {
                auto status = bind().apply(enabled ? "false" : "true");
                error = status ? "" : status.error();
                visible_ = ui.visible(b);
            }
            return;
        }
        if (!options.empty()) {
            menuLabel_ = value;
            for (auto& [name, key] : options)
                if (key == value) {
                    menuLabel_ = name;
                    break;
                }
            menuLabel_ += "  v";
            if (ui.button(b, menuLabel_) && !active()) {
                auto actions = bind();
                openMenu(ui, b, value, options, std::move(actions.apply), std::move(actions.preview));
            }
            return;
        }
        if (type == Type::Color && b.w > 50) {
            Box swatch{b.x + b.w - 25, b.y, 25, b.h};
            b.w -= 28;
            unsigned rgb = 0xffffff;
            if (value.starts_with('#') && value.size() >= 7)
                std::from_chars(value.data() + 1, value.data() + 7, rgb, 16);
            ui.fill(swatch, rgb);
            ui.outline(swatch, Palette::border);
            if (ui.click(swatch) && !active()) openPalette(ui, swatch, value, bind().apply);
        }
        bool start = ui.click(b) && !active();
        if (start) {
            auto actions = bind();
            key_ = label;
            input_ = CodeDocument{};
            left_ = 0;
            original_ = input_.text = value;
            if (type == Type::Number && ui.mouse.down) {
                double base{};
                if (!value.empty()) std::from_chars(value.data(), value.data() + value.size(), base);
                motion_.begin(ui.mouse, base, actions.motion);
                preview_ = std::move(actions.preview);
                sliding_ = true;
            }
            apply_ = std::move(actions.apply);
            check_ = std::move(actions.check);
            error.clear();
        }
        if (active() && !choosing() && label == key_) {
            box_ = ui.absolute(b);
            visible_ = ui.visible(b);
            if (sliding_) {
                const float x = ui.mouse.released && ui.mouse.hasEdgePositions ? ui.mouse.releaseX : ui.mouse.x;
                const auto number = motion_.update(x, speed_);
                moved_ = motion_.moved();
                if (moved_) {
                    auto text = InspectorNumber::text(number);
                    if (text != input_.text) {
                        input_.text = std::move(text);
                        if (valid() && preview_)
                            if (auto status = preview_(input_.text); !status) error = std::move(status).error();
                    }
                    ui.fill(b, Palette::field);
                    ui.outline(b, error.empty() ? Palette::focus : Palette::error);
                    ui.text({b.x + 6, b.y, b.w - 10, b.h}, input_.text);
                    if (!ui.mouse.down || ui.mouse.released) finish();
                    return;
                }
                if (!ui.mouse.down || ui.mouse.released) sliding_ = false;
            }
            TextInput::field(ui, b, input_, left_, true, "");
            ui.outline(b, error.empty() ? Palette::focus : Palette::error);
            if (start) {
                input_.anchor = 0;
                input_.move(input_.text.size(), true);
            }
        } else {
            if (!choosing()) ui.cursor(b, type == Type::Number ? CursorShape::ResizeHorizontal : CursorShape::Text);
            ui.fill(b, type == Type::Number && ui.hover(b) ? Palette::background : Palette::field);
            ui.outline(b, Palette::border);
            ui.text({b.x + 5, b.y, b.w - 8, b.h}, value);
        }
    }
};
}
