#pragma once
#include "TextInput.hpp"
#include "InspectorDropdown.hpp"
#include "InspectorNumber.hpp"
#include <charconv>
#include <functional>

namespace Editor {
class StageField {
  public:
    using Options = std::vector<std::pair<std::string, std::string>>;
    enum class Type { Text, Flag, Color, Number };
    using Preview = std::function<Status(std::string)>;
    struct Actions {
        std::function<Status(std::string)> apply;
        Preview preview;
    };

  private:
    InspectorDropdown menu_;
    Options options_;
    std::vector<std::string_view> labels_;
    std::string menuLabel_;
    int selected_{}, highlighted_{};
    Preview preview_;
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
    Box box_{};
    std::string key_, original_;
    std::function<Status(std::string)> apply_;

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
    bool choosing() const { return menu_.active(); }
    void choices(Surface& ui, Window* window) {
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
    bool active() const { return bool(apply_); }
    bool cancel() {
        if (!active()) return false;
        menu_.close();
        restore();
        apply_ = {};
        error.clear();
        return true;
    }
    bool finish() {
        if (!active()) return true;
        if (choosing()) return cancel();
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
        for (auto& e : events) {
            if (e.key.scancode == Key::Escape) {
                cancel();
                break;
            }
            if (e.key.scancode == Key::Enter || e.key.scancode == Key::NumpadEnter) {
                finish();
                break;
            }
            if (!e.text.empty())
                TextInput::insert(input_, e.text, true);
            else if (auto result = TextInput::edit(input_, e.key, window, true); !result)
                error = result.error();
        }
    }
    template<class PreviewFn = std::nullptr_t>
    void draw(Surface& ui, Box b, std::string_view label, std::string_view value, auto apply, Type type = Type::Text,
              const Options& options = {}, bool showLabel = true, PreviewFn preview = nullptr) {
        drawBound(ui, b, label, value, [&] { return Actions{std::move(apply), std::move(preview)}; },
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
                motion_.begin(ui.mouse, base, {});
                preview_ = std::move(actions.preview);
                sliding_ = true;
            }
            apply_ = std::move(actions.apply);
            error.clear();
        }
        if (active() && !choosing() && label == key_) {
            box_ = ui.absolute(b);
            if (sliding_) {
                const float x = ui.mouse.released && ui.mouse.hasEdgePositions ? ui.mouse.releaseX : ui.mouse.x;
                const auto number = motion_.update(x, speed_);
                moved_ = motion_.moved();
                if (moved_) {
                    auto text = InspectorNumber::text(number);
                    if (text != input_.text) {
                        auto status = preview_ ? preview_(text) : Status{};
                        error = status ? "" : status.error();
                        if (status) input_.text = std::move(text);
                    }
                    ui.fill(b, Palette::field);
                    ui.outline(b, Palette::focus);
                    ui.text({b.x + 6, b.y, b.w - 10, b.h}, input_.text);
                    if (!ui.mouse.down || ui.mouse.released) finish();
                    return;
                }
                if (!ui.mouse.down || ui.mouse.released) sliding_ = false;
            }
            TextInput::field(ui, b, input_, left_, true, "");
            ui.outline(b, Palette::focus);
            if (start) {
                input_.anchor = 0;
                input_.move(input_.text.size(), true);
            }
        } else {
            ui.fill(b, type == Type::Number && ui.hover(b) ? Palette::background : Palette::field);
            ui.outline(b, Palette::border);
            ui.text({b.x + 5, b.y, b.w - 8, b.h}, value);
        }
    }
};
}
