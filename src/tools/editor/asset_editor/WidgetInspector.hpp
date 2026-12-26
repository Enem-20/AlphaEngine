#pragma once
#include "StageField.hpp"
#include "WidgetSource.hpp"

namespace Editor {
class WidgetInspector {
    int offset_{};

  public:
    void reset() { offset_ = 0; }
    void draw(Surface& ui, int x, int w, StageField& field, const WidgetSource& model, int id, auto change) {
        int rows = std::max(1, (ui.height - 253) / 26);
        offset_ = std::max(0, offset_ + ui.scroll({x, 184, w, rows * 26}));
        int count = 0;
        auto prop = [&](std::string key, std::string fallback = "") {
            int row = count++ - offset_;
            if (row < 0 || row >= rows) return;
            StageField::Options options;
            auto type = StageField::Type::Text;
            if (WidgetFields::flag(key, model.named())) {
                type = StageField::Type::Flag;
                fallback = key == "interactable" || key == "visible" || model.named() ? "true" : "false";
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
                ui, {x, 184 + row * 26, w, 23}, key, model.value(id, key, fallback),
                [&model, change, id, key](std::string value) { return change(model.patch(id, {{key, value}})); }, type,
                std::move(options));
        };
        WidgetFields::each(model, id, prop);
        offset_ = std::min(offset_, std::max(0, count - rows));
    }
};
}
