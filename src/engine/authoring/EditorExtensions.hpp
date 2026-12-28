#pragma once

#include <span>
#include <string_view>

namespace Alpha::Engine::Authoring {

struct EditorBox {
    int x, y, width, height;
};

class EditorUI {
public:
    enum class Tone { Normal, Heading, Muted, Success, Warning, Error };
    enum class Control { Label, Button, Fill };
    using Draw = bool (*)(void*, Control, EditorBox, std::string_view, Tone, bool, bool);

private:
    void* host_;
    Draw draw_;

public:
    const int width, height;
    EditorUI(void* host, Draw draw, int width, int height)
        : host_(host), draw_(draw), width(width), height(height) {}
    void label(EditorBox box, std::string_view text, Tone tone = Tone::Normal) const {
        draw_(host_, Control::Label, box, text, tone, false, true);
    }
    bool button(EditorBox box, std::string_view text, bool active = false, bool enabled = true) const {
        return draw_(host_, Control::Button, box, text, Tone::Normal, active, enabled);
    }
    void fill(EditorBox box, Tone tone = Tone::Normal) const {
        draw_(host_, Control::Fill, box, {}, tone, false, true);
    }
    // Composed controls use the same clipped drawing and input contract as panels.
    bool toggle(EditorBox box, std::string_view title, bool& value, bool enabled = true) const {
        if (!button(box, title, value, enabled)) return false;
        value = !value;
        return true;
    }
    void meter(EditorBox box, float fraction, Tone tone = Tone::Success) const {
        if (box.width <= 0 || box.height <= 0) return;
        fill(box);
        if (!(fraction > 0)) return;
        if (fraction < 1) box.width = int(double(box.width) * fraction);
        if (box.width) fill(box, tone);
    }
    bool choice(EditorBox box, std::span<const std::string_view> labels, unsigned& index) const {
        if (labels.empty() || box.width <= 0 || box.height <= 0) return false;
        bool changed = false;
        for (unsigned i = 0; i < labels.size(); ++i) {
            const int left = int(i * std::size_t(box.width) / labels.size());
            const int end = int((i+1) * std::size_t(box.width) / labels.size());
            if (button({box.x+left, box.y, end-left, box.height}, labels[i], index==i) && i!=index) {
                index = i;
                changed = true;
            }
        }
        return changed;
    }
};

struct EditorValue {
    enum class Kind { Missing, Number, Text };
    Kind kind{};
    double number{};
    std::string_view text{};
    constexpr EditorValue() = default;
    constexpr explicit EditorValue(double n) : kind(Kind::Number), number(n) {}
    constexpr explicit EditorValue(std::string_view s) : kind(Kind::Text), text(s) {}
};

class EditorField {
public:
    using Write = bool (*)(void*, std::string_view, std::string_view, EditorValue);

private:
    void* host_;
    Write write_;

public:
    const std::string_view component, name;
    const EditorValue value;
    EditorField(void* host, Write write, std::string_view component, std::string_view name, EditorValue value)
        : host_(host), write_(write), component(component), name(name), value(value) {}
    explicit operator bool() const { return value.kind != EditorValue::Kind::Missing; }
    bool set(double number) const {
        return value.kind == EditorValue::Kind::Number && write_(host_, component, name, EditorValue(number));
    }
    bool set(std::string_view text) const {
        return value.kind == EditorValue::Kind::Text && write_(host_, component, name, EditorValue(text));
    }
};

class EditorContext {
public:
    using Read = EditorValue (*)(void*, std::string_view, std::string_view);
    using Action = bool (*)(void*, std::string_view);

private:
    void* host_;
    Read read_;
    EditorField::Write write_;
    Action action_;

public:
    const std::string_view scene, object;
    const int objectId;
    EditorContext(void* host, Read read, EditorField::Write write, Action action,
                  std::string_view scene, std::string_view object, int id)
        : host_(host), read_(read), write_(write), action_(action), scene(scene), object(object), objectId(id) {}
    EditorField field(std::string_view component, std::string_view name) const {
        return {host_, write_, component, name, read_(host_, component, name)};
    }
    bool action(std::string_view name) const { return action_(host_, name); }
};

struct EditorPanel {
    std::string_view id, title;
    void (*draw)(EditorContext&, EditorUI&);
};

struct EditorCommand {
    std::string_view id, title;
    void (*run)(EditorContext&);
};

struct EditorFieldInspector {
    std::string_view component, field;
    void (*draw)(EditorField&, EditorUI&);
};

struct EditorExtensions {
    std::span<const EditorPanel> panels{};
    std::span<const EditorCommand> commands{};
    std::span<const EditorFieldInspector> inspectors{};

    constexpr bool valid() const {
        auto name = [](std::string_view text) { return !text.empty() && !text.contains('\0'); };
        auto distinct = [](auto items, auto key) {
            for (auto& item : items) {
                if (!key(item)) return false;
                for (auto& other : items) {
                    if (&other == &item) break;
                    if constexpr (requires { item.id; }) {
                        if (item.id == other.id) return false;
                    } else if (item.component == other.component && item.field == other.field) return false;
                }
            }
            return true;
        };
        return distinct(panels, [&](auto& p) { return name(p.id) && name(p.title) && p.draw; }) &&
               distinct(commands, [&](auto& c) { return name(c.id) && name(c.title) && c.run; }) &&
               distinct(inspectors, [&](auto& f) { return name(f.component) && name(f.field) && f.draw; });
    }
};
}
