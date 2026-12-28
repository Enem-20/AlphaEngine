#pragma once

#include "InspectorField.hpp"

namespace Editor {
class PlayEdits {
    using Value = InspectorField::Value;

public:
    struct Change {
        std::string scene, object;
        int id;
        InspectorField field;
        Value before, after;
        double displayScale{1};
        bool selected{true};

        bool matches(const Scene& page, const Object& target, const InspectorField& other) const {
            if (scene != page.name || id != target.id) return false;
            auto* a = field.componentAddress();
            auto* b = other.componentAddress();
            if (a && b) return a->type == b->type && a->field == b->field;
            return field.label() == other.label();
        }
    };

private:
    std::vector<Change> changes_;

    static Status assign(GameObject& live, Document& doc, const InspectorField& field, const Value& value) {
        if (const auto* address = field.componentAddress()) {
            const auto* api = doc.catalog;
            if (!api || !api->assign) return fail("Play module cannot edit components");
            Levels::Property property{address->field};
            if (const auto* text = std::get_if<std::string>(&value)) property.text = *text;
            else if (const auto* number = std::get_if<double>(&value)) property.value = *number;
            else if (const auto* number = std::get_if<int>(&value)) property.value = *number;
            else return fail("Unsupported component value");
            if (!api->assign(&live, PlayApi::Component{address->type}, property))
                return fail("Cannot assign " + field.label() + " on the live object");
            return {};
        }
        return field.writeTransform(live.transform(), doc.edit.scene(), *doc.edit.object(), value);
    }

public:
    bool pending() const { return !changes_.empty(); }
    void discard() { changes_.clear(); }
    auto& changes() { return changes_; }

    Status write(Document& doc, GameObject* live, const InspectorField& field, const auto& input) {
        auto& selection = doc.edit;
        if (selection.selectedIds.size() > 1) return fail("Select a single object during Play");
        auto* source = selection.object();
        if (!source || !live) return fail("Play object no longer exists");
        if (!field.liveEditable()) return fail("This field cannot be edited during Play");
        auto before = field.read(selection);
        if (!before) return fail(before.error());
        auto after = [&] {
            if constexpr (std::is_arithmetic_v<std::remove_cvref_t<decltype(input)>>)
                return field.number(selection, *before, input);
            else return field.text(selection, *before, std::string(input));
        }();
        if (!after) return fail(after.error());
        if (auto* text = std::get_if<std::string>(&*after); text && text->contains('\0'))
            return fail("Component text cannot contain a null character");
        if (auto status = assign(*live, doc, field, *after); !status) return status;
        auto found = std::ranges::find_if(changes_, [&](const Change& change) {
            return change.matches(selection.scene(), *source, field);
        });
        if (*before == *after || InspectorField::isImplicitZero(*before, *after)) {
            if (found != changes_.end()) changes_.erase(found);
        } else if (found != changes_.end()) {
            found->after = std::move(*after);
        } else {
            const auto scale = field.sceneUnits() && source->spatial() ? selection.scene().display(1) : 1.;
            changes_.push_back({selection.scene().name, source->name, source->id, field,
                                std::move(*before), std::move(*after), scale});
        }
        return {};
    }

    Status apply(Document& doc) {
        if (std::ranges::none_of(changes_, &Change::selected)) {
            discard();
            return {};
        }
        auto candidate = doc.edit;
        auto& scenes = candidate.data.scenes;
        for (const auto& change : changes_) {
            if (!change.selected) continue;
            auto scene = std::ranges::find(scenes, change.scene, &Scene::name);
            if (scene == scenes.end()) return fail("Scene no longer exists: " + change.scene);
            candidate.page = int(scene - scenes.begin());
            candidate.index = scene->indexOf(change.id);
            const auto* object = candidate.object();
            if (!object || object->name != change.object) return fail("Object changed: " + change.object);
            auto current = change.field.read(candidate);
            if (!current || *current != change.before)
                return fail("Field changed: " + change.object + " / " + change.field.label());
            if (auto status = change.field.write(candidate, change.after); !status) return status;
        }
        if (auto status = candidate.data.validate(validator(doc.catalog)); !status) return status;
        doc.store("Apply Play edits");
        doc.edit.data = std::move(candidate.data);
        discard();
        return {};
    }
};
}
