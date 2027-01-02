#pragma once

#include "Project.hpp"
#include "Surface.hpp"

namespace Editor {
// Paths come from the game's reflected network bindings. Keep removed fields
// visible until the author clears them, even across a module reload.
struct ReplicationInspector {
    using Component = PlayApi::Component;
    using Property = Alpha::Engine::Levels::Property;
    using Network = NetworkAuthoring;

    static void fields(const Object& object, const Component& identity, auto find, auto visit) {
        const auto selected = Network::selected(identity);
        for (const auto& component : object.components)
            if (const auto* source = find(component.type))
                for (const auto& name : source->replicable)
                    visit(std::string_view(name), false);
        Network::each(selected, [&](auto name) {
            if (!Network::available(object, name, find)) visit(name, true);
        });
    }
    static int extraRows(const Object& object, const Component& identity, auto find) {
        int count = !std::ranges::contains(identity.fields, std::string_view("fields"), &Property::name);
        fields(object, identity, find, [&](auto, bool) { ++count; });
        return count;
    }
    static Status toggle(Document& doc, Component& identity, std::string_view name, bool checked) {
        auto next = identity;
        auto it = std::ranges::find(next.fields, std::string_view("fields"), &Property::name);
        if (it == next.fields.end()) it = next.fields.emplace(next.fields.end(), "fields");
        it->text = Network::edit(Network::selected(identity), [&](auto path) { return path == name; },
                                 checked ? name : std::string_view{});
        if (auto validate = validator(doc.catalog))
            if (auto status = validate(next); !status) return status;
        doc.store(std::string(checked ? "Replicate " : "Stop replicating ") + std::string(name));
        identity.fields = std::move(next.fields);
        return {};
    }
    static bool draw(Surface& ui, Document& doc, Component& identity, auto find, int x, int top, int w,
                     int& row, int rows, bool edit, std::string& error) {
        const int heading = row++;
        std::string_view clicked;
        bool enable{};
        fields(*doc.edit.object(), identity, find, [&](auto name, bool missing) {
            const int index = row++;
            if (index < 0 || index >= rows) return;
            bool checked = missing;
            Network::each(Network::selected(identity), [&](auto path) { checked |= path == name; });
            const int y = top + index * 30;
            const Box area{x, y, w, 24}, tick{x + 2, y + 4, 17, 17};
            if (edit && ui.hover(area)) ui.fill(area, Palette::hover);
            ui.fill(tick, checked ? Palette::accent : Palette::inset);
            ui.outline(tick, edit ? Palette::focus : Palette::divider);
            if (checked) ui.text(tick, "x", Palette::text, true);
            ui.text({x + 26, y, w - 26 - (missing ? 65 : 0), 24}, name, edit ? Palette::text : Palette::disabled);
            if (missing) ui.text({x + w - 63, y, 63, 24}, "Missing", Palette::muted);
            if (edit && ui.click(area)) {
                clicked = name;
                enable = !checked;
            }
        });
        if (heading >= 0 && heading < rows) {
            const bool empty = row == heading + 1;
            ui.text({x, top + heading * 30, w, 24}, empty ? "No replicable fields attached" : "Replicate fields",
                    empty ? Palette::muted : Palette::heading);
        }
        if (clicked.empty()) return false;
        if (auto result = toggle(doc, identity, clicked, enable); !result) error = result.error();
        return true;
    }
};
}
