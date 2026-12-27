#pragma once
#include "InspectorRows.hpp"
#include "StageField.hpp"
#include "WidgetSource.hpp"

namespace Editor {
class WidgetInspector {
    int offset_{};

  public:
    void reset() { offset_ = 0; }
    void draw(Surface& ui, int x, int w, StageField& field, const WidgetSource& model, int id, auto change) {
        InspectorRows rows(ui, {x, 184, w, ui.height - 253}, offset_, [&] {
            int count = 0;
            WidgetFields::each(model, id, [&](const auto&...) { ++count; });
            return count;
        });
        auto prop = [&](std::string key, std::string fallback = "") {
            int y = rows.next();
            if (y < 0) return;
            StageField::Options options;
            auto type = StageField::Type::Text;
            if (WidgetFields::flag(key, model.named())) {
                type = StageField::Type::Flag;
                fallback = key == "interactable" || key == "visible" || (model.named() && key == "wrapText") ? "true" : "false";
            } else if (WidgetFields::color(key, model.named())) {
                type = StageField::Type::Color;
            } else if (key == "align") {
                fallback = model.named() ? "1" : "center";
                options = {{"Left", model.named() ? "1" : "left"},
                           {"Center", model.named() ? "2" : "center"},
                           {"Right", model.named() ? "4" : "right"}};
            } else if (key == "anchor") {
                fallback = "center";
                for (auto name : UI::PanelStyle::names)
                    options.emplace_back(name, name);
            }
            field.draw(
                ui, {x, y, w, 23}, key, model.value(id, key, fallback),
                [&model, change, id, key](std::string value) { return change(model.patch(id, {{key, value}})); }, type,
                std::move(options));
        };
        WidgetFields::each(model, id, prop);
    }
};
}
