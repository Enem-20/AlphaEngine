#pragma once
#include "TextInput.hpp"
#include "InspectorDropdown.hpp"
#include <charconv>
#include <functional>

namespace Editor {
class StageField {
  public:
    using Options = std::vector<std::pair<std::string, std::string>>;
    enum class Type { Text, Flag, Color };

  private:
    InspectorDropdown menu_;
    Options options_;
    int selected_{};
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
    void openMenu(Surface& ui, Box box, const std::string& value, Options items, auto apply) {
        if (active()) return;
        selected_ = -1;
        for (int i = 0; i < int(items.size()); ++i)
            if (items[i].second == value) selected_ = i;
        menu_.open(ui.absolute(box), std::max(0, selected_));
        options_ = std::move(items);
        apply_ = std::move(apply);
    }
    void openPalette(Surface& ui, Box box, const std::string& value, auto apply) {
        openMenu(ui, box, value, palette(value), std::move(apply));
    }
    std::string error;
    bool choosing() const { return menu_.active(); }
    void choices(Surface& ui, Window* window) {
        std::vector<std::string_view> labels;
        for (auto& [label, value] : options_)
            labels.push_back(label);
        int next = menu_.draw(ui, labels, selected_, window);
        if (!menu_.active()) {
            auto apply = std::move(apply_);
            apply_ = {};
            if (next >= 0) {
                auto status = apply(options_[next].second);
                error = status ? "" : status.error();
            }
            options_.clear();
        }
    }
    bool inside(const auto& mouse) const { return box_.contains(mouse.x, mouse.y); }
    bool active() const { return bool(apply_); }
    bool cancel() {
        if (!active()) return false;
        menu_.close();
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
    void draw(Surface& ui, Box b, std::string label, std::string value, auto apply, Type type = Type::Text,
              const Options& options = {}, bool showLabel = true) {
        int width = showLabel ? std::min(115, b.w / 2) : 0;
        if (showLabel) ui.text({b.x, b.y, width, b.h}, label);
        b.x += width;
        b.w -= width;
        if (type == Type::Flag) {
            bool enabled = value == "true";
            if (ui.button(b, enabled ? "On" : "Off", enabled, !active())) {
                auto status = apply(enabled ? "false" : "true");
                error = status ? "" : status.error();
            }
            return;
        }
        if (!options.empty()) {
            auto current = value;
            for (auto& [name, key] : options)
                if (key == value) current = name;
            if (ui.button(b, current + "  v")) openMenu(ui, b, value, options, std::move(apply));
            return;
        }
        if (type == Type::Color && b.w > 50) {
            Box swatch{b.x + b.w - 25, b.y, 25, b.h};
            b.w -= 28;
            unsigned rgb = 0xffffff;
            if (value.starts_with('#') && value.size() >= 7)
                std::from_chars(value.data() + 1, value.data() + 7, rgb, 16);
            ui.fill(swatch, rgb);
            ui.outline(swatch, 0x777777);
            if (ui.click(swatch)) {
                openPalette(ui, swatch, value, std::move(apply));
            }
        }
        bool start = ui.click(b) && !active();
        if (start) {
            key_ = label;
            input_ = CodeDocument{};
            left_ = 0;
            original_ = input_.text = value;
            apply_ = std::move(apply);
            error.clear();
        }
        if (active() && !choosing() && label == key_) {
            box_ = ui.absolute(b);
            TextInput::field(ui, b, input_, left_, true, "");
            if (start) {
                input_.anchor = 0;
                input_.move(input_.text.size(), true);
            }
        } else {
            ui.fill(b, 0x202122);
            ui.text({b.x + 5, b.y, b.w - 8, b.h}, value);
        }
    }
};
}
