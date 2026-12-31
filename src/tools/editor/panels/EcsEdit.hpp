#pragma once

#include "PlayApi.hpp"
#include "TextInput.hpp"
#include <charconv>
#include <cmath>
#include <memory>

namespace Editor {
// Session-only edits. Retain the target ID and field names across events,
// never a component address or an object pointer from the runtime.
class EcsEdit {
    using Debug = Alpha::Engine::Authoring::EcsDebug;
    using Property = Alpha::Engine::Levels::Property;
    struct Draft {
        std::uint64_t id;
        std::string type, field, error;
        CodeDocument input;
        int left{};
        bool submit{};
    };
    std::unique_ptr<Draft> draft_;
    const PlayApi* module_{};
    std::vector<ComponentSource> types_;

    static std::string_view trim(std::string_view s) {
        while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
        while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
        return s;
    }
    static bool parse(std::string_view text, auto& number) {
        text = trim(text);
        if (text.empty()) return false;
        auto end = text.data() + text.size();
        auto [ptr, error] = std::from_chars(text.data(), end, number);
        return error == std::errc{} && ptr == end && std::isfinite(number);
    }
    static auto* axis(Alpha::Engine::Transform& transform, std::string_view key) {
        if (key == "position") return &transform.position;
        if (key == "rotation") return &transform.rotation;
        if (key == "scale") return &transform.scale;
        return static_cast<Alpha::Engine::Vec3*>(nullptr);
    }
    static bool vector(std::string_view text, Alpha::Engine::Vec3& value) {
        auto next = [&](float& number) {
            const auto cut = text.find(',');
            if (cut == text.npos || !parse(text.substr(0, cut), number)) return false;
            text.remove_prefix(cut + 1);
            return true;
        };
        return next(value.x) && next(value.y) && parse(text, value.z);
    }
    static bool number(const ComponentSource& source, std::string_view key, std::string_view text, double& out) {
        if (text == "true") out = 1;
        else if (text == "false") out = 0;
        else if (!parse(text, out)) return false;
        bool choice{};
        for (const auto& entry : source.choices) if (entry.field == key) {
            choice = true;
            if (entry.value == out) return true;
        }
        if (choice || text == "true" || text == "false") return false;
        for (const auto& range : source.numbers) if (range.field == key)
            return out >= range.minimum && out <= range.maximum &&
                   (!range.integral || (std::trunc(out) == out && std::abs(out) <= 9007199254740991.));
        return false;
    }
    std::string apply(Alpha::Engine::GameObject& object, const ComponentSource* source, const Property* field) const {
        const auto& d = *draft_;
        if (object.id() != d.id) return "Object changed";
        if (d.type == "Transform") {
            Alpha::Engine::Vec3 value;
            auto* target = axis(object.transform(), d.field);
            if (!target || !vector(d.input.text, value)) return "Expected x, y, z";
            *target = value;
            return {};
        }
        if (!source || !field || !module_ || !module_->assign) return "Unavailable";
        Property input{d.field};
        if (field->text) input.text = d.input.text;
        else if (!number(*source, d.field, d.input.text, input.value)) return "Invalid value";
        PlayApi::Component component{d.type, {input}};
        if (module_->validate && !module_->validate(component)) return "Invalid field";
        if (!module_->assign(&object, component, input)) return "Cannot assign";
        return {};
    }

public:
    void cancel() { draft_.reset(); }
    bool editing() const { return bool(draft_); }
    std::string_view heading() const {
        if (!draft_) return "Live · temporary";
        return draft_->error.empty() ? std::string_view("Enter / Esc") : std::string_view(draft_->error);
    }
    bool invalid() const { return draft_ && !draft_->error.empty(); }
    void events(const std::vector<TextInput::Input>& input, Window* window) {
        for (const auto& event : input) {
            auto& d = *draft_;
            d.error.clear();
            const auto key = event.key.scancode;
            if (key == Key::Escape) return cancel();
            if (key == Key::Enter || key == Key::NumpadEnter) { d.submit = true; return; }
            if (!event.text.empty()) TextInput::insert(d.input, event.text, true);
            else (void)TextInput::edit(d.input, event.key, window, true);
        }
    }
    const ComponentSource* schema(const PlayApi* api, std::string_view type) {
        if (api != module_) {
            cancel();
            types_.clear();
            module_ = api;
            if (api && api->describe && api->assign) api->describe(types_);
        }
        if (type == "Primitive3D" || type.starts_with("Lua/") || type.starts_with("UI/")) return nullptr;
        for (const auto& source : types_) if (source.value.type == type) return &source;
        return nullptr;
    }
    bool draw(Surface& ui, Box box, Alpha::Engine::GameObject& object, const std::string& type,
              const Debug::Field& field, const ComponentSource* source, auto& play) {
        const Property* property{};
        if (source) for (const auto& item : source->value.fields)
            if (item.name == field.name) { property = &item; break; }
        if (type == "Transform") {
            if (!axis(object.transform(), field.name)) return false;
        } else if (!property || (property->text && !module_->currentText)) return false;
        ui.cursor(box, CursorShape::Text);
        if (ui.hover(box)) ui.fill(box, Palette::hover);
        if (ui.click(box)) {
            play.paused = true;
            if constexpr (requires { play.step = false; }) play.step = false;
            draft_ = std::make_unique<Draft>();
            draft_->id = object.id();
            draft_->type = type;
            draft_->field = field.name;
            draft_->input.text = property && property->text
                ? module_->currentText(&object, source->value, *property) : field.value;
        }
        if (!draft_ || draft_->id != object.id() || draft_->type != type || draft_->field != field.name) return false;
        auto& d = *draft_;
        if (d.submit) {
            d.submit = false;
            d.error = apply(object, source, property);
            if (d.error.empty()) { cancel(); return false; }
            d.input.anchor = 0;
            d.input.move(d.input.text.size(), true);
        }
        TextInput::field(ui, box, d.input, d.left, true, "", true);
        if (invalid()) ui.outline(box, Palette::warning);
        return true;
    }
};
}
