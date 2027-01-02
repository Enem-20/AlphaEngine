#pragma once

#include "ComponentAttachment.hpp"
#include "HierarchyAction.hpp"
#include "InspectorController.hpp"
#include "LiveInspector.hpp"

namespace Editor {
// Scene and Origin share this form. Dispatch navigation and structural edits
// only after the scroll region releases its references to the selected object.
struct ObjectInspector {
    using Action = HierarchyAction;
    Surface& ui;
    InspectorController& inspector;
    ComponentInspector& components;
    int x, w;

    static constexpr int objectTop = 158, actionsY = 278, originY = 310, overridesY = 333;

    static constexpr ObjectTransformLayout layout(const Object& object, bool edit, bool stage) {
        constexpr int padding = 4;
        if (edit && stage && object.origin.empty()) return {actionsY + 25 + padding};
        if (edit && !stage && !object.origin.empty()) return {overridesY + 24 + padding};
        return {originY + 24 + padding};
    }

    Action origin(const Object& object, bool stage) const {
        if (object.origin.empty())
            return !stage && ui.button({x, originY, w, 24}, "Create Origin") ? Action::CreateOrigin : Action::None;
        if (ui.button({x, originY, w, stage ? 24 : 22}, "View Origin / " + object.origin)) return Action::ViewOrigin;
        if (stage) return Action::None;
        if (ui.button({x, overridesY, w * 2 / 5 - 2, 24}, "Apply All")) return Action::ApplyOrigin;
        if (ui.button({x + w * 2 / 5, overridesY, w * 3 / 10 - 2, 24}, "Revert")) return Action::RevertOrigin;
        if (ui.button({x + w * 7 / 10, overridesY, w * 3 / 10, 24}, "Unpack")) return Action::UnpackOrigin;
        return Action::None;
    }

    Action identity(Document& doc, Object& object, bool edit, bool stage, bool protectedSelection,
                    const GameObject* live, int bottom) const {
        const bool linked = edit && !stage && object.originNode;
        auto box = ui.group({x - 7, objectTop, w + 14, bottom - objectTop}, "Object", linked ? 96 : 0);
        if (linked && ui.button({x + w - 89, 159, 88, 23}, "Overrides")) inspector.overrides.open(doc);
        inspector.textField(box.y, InspectorField::name(), object.name);
        ui.text({x, 218, 53, 23}, "Shape", Palette::muted);
        if (object.rendererType() == "Primitive3D") {
            if (ui.button({x + 54, 218, w - 54, 23}, object.parts.shape, false, edit)) {
                doc.store("Change shape");
                object.parts.shape = object.parts.shape == "Cube" ? "Pyramid" : "Cube";
            }
        } else {
            ui.text({x + 60, 218, w - 60, 23}, object.renderable() ? object.rendererType() : "None", Palette::text);
        }
        auto& scene = doc.edit.scene();
        const int parent = doc.objectIndex(doc.edit.object()->parent);
        ui.text({x, 248, 53, 23}, "Parent", Palette::muted);
        if (parent < 0) {
            ui.text({x + 60, 248, w - 60, 23}, stage ? "Origin root" : "Scene root");
        } else {
            if (ui.button({x + 54, 248, w - 126, 23}, scene.objects[parent].name)) return Action::SelectParent;
            if (ui.button({x + w - 70, 248, 70, 23}, "Detach", false, edit && !protectedSelection))
                return Action::Detach;
        }
        ui.separator({x, 272, w, 5});
        if (!edit) {
            const bool active = live && live->active();
            if (ui.button({x, actionsY, w / 2 - 2, 25}, active ? "Active" : "Inactive", active, live != nullptr))
                return Action::TogglePlayActive;
            if (ui.button({x + w / 2, actionsY, w - w / 2, 25}, "Reset pose", false, live != nullptr))
                return Action::ResetPlayPose;
            if (ui.button({x, originY, w, 24}, "Keep pose on Stop", false, live != nullptr)) return Action::KeepPose;
            return Action::None;
        }
        if (ui.button({x, actionsY, w / 2 - 2, 25}, "Duplicate", false, edit && !protectedSelection))
            return Action::Duplicate;
        if (ui.button({x + w / 2, actionsY, w / 2, 25}, "Delete", false,
                      edit && !protectedSelection && scene.canErase(doc.edit.index))) return Action::Delete;
        return origin(object, stage);
    }

    bool appearance(Document& doc, Object& object, bool edit, int top, ComponentSection section, auto& palette) const {
        const auto group = ui.group(section.group(top, section.toolbar - top - 4), object.rendererType(), 75);
        components.referenceSource(ui, doc, {x, top, w - 74, 23}, object.rendererType());
        if (ui.button({x + w - 69, top + 1, 68, 24}, "Remove", false, edit)) {
            ComponentAttachment::removeRenderer(doc, object);
            return false;
        }
        inspector.textField(group.y, InspectorField::color(), object.color);
        Box swatch{x, top + 58, w, 10};
        ui.rawFill(swatch, object.rgb());
        if (edit && ui.click(swatch)) palette(swatch, object.color);
        int row = top + 72;
        if (object.rendererType() == "MeshRenderer") {
            inspector.textField(row, InspectorField::model(), object.model);
            row += 30;
        }
        components.materials.field(ui, x, row, w, object.material, edit);
        return true;
    }

    Action draw(Document& doc, GameObject* runtime, bool edit, bool stage, bool protectedSelection,
                auto palette, auto list) const {
        auto* object = doc.edit.object();
        if (inspector.overrides.draw(ui, doc, x, w, edit && !stage)) return Action::None;
        std::optional<LiveInspector> live;
        if (runtime) object = &live.emplace(*object, *runtime).value;
        const auto transform = layout(*object, edit, stage);
        const int renderer = object->spatial() ? transform.bottom3D() : transform.bottom2D(object->renderable());
        const int height = !object->renderable() ? 0 : object->rendererType() == "MeshRenderer" ? 134 : 104;
        const ComponentSection section{x, w, transform.top, renderer + height};
        Action action{};
        inspector.body(x, w, section.toolbar + ComponentSection::headerHeight, [&] {
            action = identity(doc, *object, edit, stage, protectedSelection, runtime, section.top);
            if (action != Action::None) return;
            ui.group(section.group(transform.top, renderer - transform.top - 4), object->transformType(), 75);
            components.referenceSource(ui, doc, {x, transform.top, w - 74, 23}, "Transform");
            section.required(ui, transform.top);
            inspector.transform(doc, x, w, transform, *object, runtime, edit);
            if (object->renderable() && !appearance(doc, *object, edit, renderer, section, palette)) return;
            if (ui.height >= section.toolbar + 195) {
                list(section);
            } else {
                const auto header = section.header(ui, edit);
                section.frame(ui, section.toolbar + ComponentSection::headerHeight - 2);
                header.caption(ui);
                if (header.add(ui, edit)) action = Action::AddComponent;
            }
        });
        return action;
    }
};
}
