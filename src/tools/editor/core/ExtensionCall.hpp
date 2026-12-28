#pragma once

#include "InspectorEdit.hpp"
#include "Surface.hpp"
#include <Alpha/Engine/Authoring/EditorExtensions.hpp>

namespace Editor {
class ExtensionCall {
    using Context = Authoring::EditorContext;
    using UI = Authoring::EditorUI;
    using Field = Authoring::EditorField;
    using Value = Authoring::EditorValue;
    Document& document_;
    std::string command_;
    std::optional<InspectorField> field_;
    std::variant<double, std::string> replacement_;

    static Value read(void* host, std::string_view component, std::string_view key) {
        auto& selection = static_cast<ExtensionCall*>(host)->document_.edit;
        const auto* object = selection.object();
        if (!object) return {};
        for (const auto& entry : object->components) {
            if (entry.type != component) continue;
            for (const auto& field : entry.fields) {
                if (field.name != key) continue;
                if (field.text) return Value(*field.text);
                if (component == "Primitive3D" && (key == "width" || key == "height" || key == "depth"))
                    return Value(selection.scene().display(int(field.value)));
                return Value(field.value);
            }
        }
        return {};
    }
    static bool write(void* host, std::string_view component, std::string_view key, Value value) {
        auto& self = *static_cast<ExtensionCall*>(host);
        if (self.pending() || !self.document_.edit.object()) return false;
        if (value.kind == Value::Kind::Text) {
            if (value.text.contains('\0')) return false;
            self.replacement_ = std::string(value.text);
        } else if (value.kind == Value::Kind::Number && std::isfinite(value.number)) {
            self.replacement_ = value.number;
        } else return false;
        self.field_ = InspectorField::component(component, key);
        return true;
    }
    static bool request(void* host, std::string_view command) {
        auto& self = *static_cast<ExtensionCall*>(host);
        static constexpr std::string_view allowed[]{"Focus", "Fit", "Grid", "Snap", "Refresh", "New",
            "NewChild", "Unparent", "Duplicate", "AddComponent", "UndoScene", "RedoScene", "SaveScene"};
        if (self.pending() || !std::ranges::contains(allowed, command)) return false;
        self.command_ = command;
        return true;
    }
    static bool control(void* host, UI::Control kind, Authoring::EditorBox area, std::string_view text,
                        UI::Tone tone, bool active, bool enabled) {
        auto& ui = *static_cast<Surface*>(host);
        if (area.x < 0 || area.y < 0 || area.x >= ui.width || area.y >= ui.height ||
            area.width <= 0 || area.height <= 0) return false;
        const Box box{area.x, area.y, std::min(area.width, ui.width - area.x), std::min(area.height, ui.height - area.y)};
        if (kind == UI::Control::Button) return ui.button(box, text, active, enabled);
        constexpr Palette::Role tones[]{Palette::text, Palette::heading, Palette::muted, Palette::success,
                                       Palette::warning, Palette::error};
        if (unsigned(tone) >= std::size(tones)) return false;
        auto color = tones[unsigned(tone)];
        if (kind == UI::Control::Fill) ui.fill(box, tone == UI::Tone::Normal ? Palette::section : color);
        else ui.text(box, text, color);
        return false;
    }
    static void paint(Surface& ui, Box area, auto&& callback) {
        ui.region(area, 0, 0, area.w, area.h, [&] {
            UI controls{&ui, control, area.w, area.h};
            callback(controls);
        });
    }
    Context context() {
        auto& edit = document_.edit;
        const auto* item = edit.object();
        return {this, read, write, request, edit.scene().name,
                item ? std::string_view(item->name) : std::string_view{}, item ? item->id : 0};
    }

public:
    explicit ExtensionCall(Document& document) : document_(document) {}
    bool pending() const { return field_ || !command_.empty(); }
    void command(const Authoring::EditorCommand& entry) {
        auto data = context();
        entry.run(data);
    }
    void panel(const Authoring::EditorPanel& entry, Surface& ui, Box area) {
        auto data = context();
        paint(ui, area, [&](UI& view) { entry.draw(data, view); });
    }
    bool inspect(const Authoring::EditorExtensions& extensions, Surface& ui, Box area,
                 std::string_view component, std::string_view key) {
        for (const auto& entry : extensions.inspectors) {
            if (entry.component != component || entry.field != key) continue;
            auto field = context().field(component, key);
            if (!field) return false;
            paint(ui, area, [&](UI& view) { entry.draw(field, view); });
            return true;
        }
        return false;
    }
    void finish(auto&& apply, auto&& action) {
        if (!command_.empty()) action(std::exchange(command_, {}));
        else if (field_) {
            auto field = std::move(*field_);
            field_.reset();
            std::visit([&](auto& value) { apply(std::move(field), std::move(value)); }, replacement_);
        }
    }
};
}
