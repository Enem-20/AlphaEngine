#pragma once

#include "ComponentInspector.hpp"

namespace Editor {
struct InspectorEdit {
    static Status apply(Document& document, const std::string& field, std::string draft) {
        auto edit = document.edit;
        if (field == "Scene")
            edit.scene().name = draft;
        else if (field == "Canvas W" || field == "Canvas H") {
            int& size = field == "Canvas W" ? edit.scene().canvasWidth : edit.scene().canvasHeight;
            auto end = draft.data() + draft.size();
            auto [last, error] = std::from_chars(draft.data(), end, size);
            if (last != end || error != std::errc{} || size < 1) {
                return fail(field + " must be an integer greater than zero");
            }
        } else if (auto* o = edit.object()) {
            if (field == "Name")
                o->name = draft;
            else if (field == "Color")
                o->color = draft;
            else if (o->spatial() && (field.starts_with("Scale ") || field == "Unit size" ||
                     field == "X" || field == "Y" || field == "Z" ||
                     field == "Width" || field == "Height" || field == "Depth")) {
                double n{};
                std::ranges::replace(draft, ',', '.');
                auto end = draft.data() + draft.size();
                auto parsed = std::from_chars(draft.data(), end, n);
                if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(n)) {
                    return fail("Expected a number");
                }
                if (field == "Unit size")
                    edit.scene().unitScale = n;
                else if (field.starts_with("Scale ")) {
                    auto& axis = field == "Scale X" ? o->scaleX : field == "Scale Y" ? o->scaleY : o->scaleZ;
                    axis = n >= .0001 && n <= 10000 ? float(n) : 0.f;
                } else {
                    auto& axis = field == "X" ? o->x : field == "Y" ? o->y : field == "Z" ? o->z :
                                 field == "Width" ? o->width : field == "Height" ? o->height : o->depth;
                    if (!edit.scene().stored(n, axis)) {
                        return fail("Value outside scene range");
                    }
                }
            } else if (field.contains('.')) {
                if (auto status = ComponentInspector::change(*o, field, draft); !status) {
                    return status;
                }
            } else {
                int number{};
                const auto end = draft.data() + draft.size();
                auto parse = std::from_chars(draft.data(), end, number);
                if (parse.ec != std::errc{} || parse.ptr != end) {
                    return fail("Expected an integer");
                }
                if (field == "X")
                    o->x = number;
                if (field == "Y")
                    o->y = number;
                if (field == "Width")
                    o->width = number;
                if (field == "Height")
                    o->height = number;
                if (field == "Z")
                    o->z = number;
                if (field == "Rot X")
                    o->rx = number;
                if (field == "Rot Y")
                    o->ry = number;
                if (field == "Rot Z")
                    o->rz = number;
                if (field == "Depth")
                    o->depth = number;
                if (field == "FOV")
                    o->width = number;
                if (field == "Priority")
                    o->setCameraPriority(number);
            }
        }
        auto valid = edit.scene().propagate(document.edit.scene());
        if (valid)
            valid = edit.data.validate(validator(document.catalog));
        if (valid) {
            document.store("Edit " + field);
            document.edit = std::move(edit);
        }
        return valid;
    }
};
}
