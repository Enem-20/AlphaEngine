#pragma once

#include "PlayEdits.hpp"
#include "ComponentInspector.hpp"
#include "InspectorNumber.hpp"

namespace Editor {
class PlayEditDialog {
    const ComponentInspector& components_;
    int offset_{};
    std::string issue_;

    std::string label(const PlayEdits::Change& change, const InspectorField::Value& value) const {
        return std::visit([&]<class T>(const T& v) -> std::string {
            if constexpr (std::is_same_v<T, std::string>) return "\"" + v + "\"";
            else if constexpr (std::is_arithmetic_v<T>) {
                if (const auto* address = change.field.componentAddress())
                    if (const auto* type = components_.find(address->type))
                        for (const auto& option : type->choices)
                            if (option.field == address->field && option.value == v) return option.label;
                return InspectorNumber::text(v * change.displayScale);
            }
            else return "Default";
        }, value);
    }

public:
    explicit PlayEditDialog(const ComponentInspector& components) : components_(components) {}
    Status draw(Surface& ui, Box box, Document& doc, PlayEdits& edits) {
        auto& changes = edits.changes();
        const int x = box.x + 12, width = box.w - 24;
        const int top = box.y + 12, bottom = box.y + box.h - 37;
        ui.fill(box, Palette::panel);
        ui.outline(box, Palette::focus);
        ui.text({x, top, width - 114, 23}, "Keep Play edits?", Palette::heading);
        const bool all = ui.button({x + width - 107, top, 50, 23}, "All");
        const bool none = ui.button({x + width - 53, top, 53, 23}, "None");
        if (all || none)
            for (auto& change : changes) change.selected = all;
        const int rows = std::max(1, (bottom - top - 56) / 44);
        offset_ = std::clamp(offset_ + ui.scroll(box), 0, std::max(0, int(changes.size()) - rows));
        for (int i = offset_; i < int(changes.size()) && i < offset_ + rows; ++i) {
            auto& change = changes[i];
            const int y = top + 30 + (i - offset_) * 44;
            const Box row{x, y, width, 42};
            if (ui.click(row)) change.selected = !change.selected;
            ui.fill(row, ui.hover(row) ? Palette::hover : i % 2 ? Palette::surface : Palette::field);
            ui.text({x + 4, y + 9, 32, 23}, change.selected ? "[x]" : "[ ]", Palette::heading);
            ui.text({x + 38, y, width - 40, 21}, change.scene + " / " + change.object + " / " + change.field.label());
            ui.text({x + 38, y + 20, width - 40, 21},
                    label(change, change.before) + "  ->  " + label(change, change.after), Palette::secondary);
        }
        const auto selected = std::ranges::count(changes, true, &PlayEdits::Change::selected);
        const auto summary = std::to_string(selected) + " of " + std::to_string(changes.size()) + " selected";
        ui.text({x, bottom - 24, width, 22}, issue_.empty() ? summary : issue_, issue_.empty() ? Palette::muted : Palette::error);
        if (ui.button({x, bottom, 106, 25}, "Discard all")) edits.discard();
        else if (ui.button({x + width - 138, bottom, 138, 25}, "Apply selected", true, selected != 0)) {
            auto status = edits.apply(doc);
            if (!status) {
                issue_ = status.error();
                return status;
            }
        }
        if (!edits.pending()) {
            issue_.clear();
            offset_ = 0;
        }
        return {};
    }
};
}
