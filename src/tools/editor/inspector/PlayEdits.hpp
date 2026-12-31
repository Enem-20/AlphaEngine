#pragma once

#include "InspectorField.hpp"
#include "UndoTree.hpp"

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
    // Live values and the proposal shown at Stop are independent. The game
    // may move an object between edits, or an edit may remove a proposal.
    struct Delta {
        InspectorField field;
        Value original, previous, proposed;
        Value liveBefore, liveAfter;
    };
    struct Action {
        std::string scene, object;
        int id{};
        GameObject::Handle instance{};
        std::vector<Delta> fields;
        std::optional<bool> active;

        Action() = default;
        Action(Selection& selection, GameObject& live)
            : scene(selection.scene().name), object(selection.object()->name),
              id(selection.object()->id), instance(live.id()) {}
    };
    UndoTree<Action, 64> history_;
    std::vector<Change> changes_;

    auto proposal(const Scene& scene, const Object& source, const InspectorField& field) {
        return std::ranges::find_if(changes_, [&](const Change& change) {
            return change.matches(scene, source, field);
        });
    }
    void stage(Action& action, Selection& selection, const InspectorField& field, Value before, Value after,
               Value liveBefore = {}, Value liveAfter = {}) {
        auto found = proposal(selection.scene(), *selection.object(), field);
        const auto& previous = found == changes_.end() ? before : found->after;
        if (liveBefore == liveAfter && (previous == after || InspectorField::isImplicitZero(previous, after))) return;
        action.fields.push_back({field, before, previous, std::move(after), std::move(liveBefore), std::move(liveAfter)});
    }
    void record(const Scene& scene, const Object& source, const Action& action, bool forward) {
        for (const auto& delta : action.fields) {
            const auto& field = delta.field;
            const auto& after = forward ? delta.proposed : delta.previous;
            auto found = proposal(scene, source, field);
            if (delta.original == after || InspectorField::isImplicitZero(delta.original, after)) {
                if (found != changes_.end()) changes_.erase(found);
            } else if (found != changes_.end()) {
                found->after = after;
            } else {
                const auto scale = field.sceneUnits() && source.spatial() ? scene.display(1) : 1.;
                changes_.push_back({scene.name, source.name, source.id, field, delta.original, after, scale});
            }
        }
    }
    void remember(Selection& selection, Action action) {
        if (action.fields.empty() && !action.active) return;
        record(selection.scene(), *selection.object(), action, true);
        history_.append("Play edit", std::move(action));
    }

    static Result<Value> current(GameObject& live, const PlayApi* api, const InspectorField& field, const Value& kind) {
        if (auto* axis = field.transformAxis(live.transform())) return *axis;
        const auto* address = field.componentAddress();
        if (!api || !address) return fail("Play module cannot read this field");
        PlayApi::Component component{address->type};
        Levels::Property property{address->field};
        if (std::holds_alternative<std::string>(kind)) {
            if (!api->currentText) return fail("Play module cannot read text");
            return api->currentText(&live, component, property);
        }
        if (!api->current) return fail("Play module cannot read numbers");
        return api->current(&live, component, property);
    }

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

    Status replay(Document& doc, auto& resolve, const Action& action, bool forward) {
        auto& scene = doc.edit.scene();
        const int index = scene.indexOf(action.id);
        if (scene.name != action.scene || index < 0 || scene.objects[index].name != action.object)
            return fail("Play source object changed");
        auto* live = resolve(unsigned(index));
        if (!live || live->id() != action.instance) return fail("Play object no longer exists");
        if (action.active) {
            const bool enabled = forward ? *action.active : !*action.active;
            live->setActive(enabled);
            if (live->active() != enabled) return fail("Cannot change Play object activity");
        }
        // An action edits one component property or any number of transform
        // axes. Restore axes exactly, without quantizing to scene units.
        for (const auto& delta : action.fields) {
            if (delta.liveBefore == delta.liveAfter) continue;
            const auto& value = forward ? delta.liveAfter : delta.liveBefore;
            if (auto* axis = delta.field.transformAxis(live->transform())) *axis = std::get<float>(value);
            else if (auto s = assign(*live, doc, delta.field, value); !s) return s;
        }
        record(scene, scene.objects[index], action, forward);
        return {};
    }

public:
    bool pending() const { return !changes_.empty(); }
    bool canUndo() const { return history_.target(false) != 0; }
    bool canRedo() const { return history_.target(true) != 0; }
    void clearHistory() { history_.reset(); }
    void discard() { changes_.clear(); clearHistory(); }
    auto& changes() { return changes_; }

    Status undo(Document& doc, auto&& resolve, bool redo = false) {
        const auto start = history_.head();
        Status result;
        history_.visit(history_.target(redo), [&](const Action& action, bool forward) {
            result = replay(doc, resolve, action, forward);
        });
        if (!result) history_.visit(start, [](const Action&, bool) {});
        return result;
    }

    Status setActive(Document& doc, GameObject* live, bool active) {
        if (!live || !doc.edit.object() || doc.edit.selectedIds.size() > 1)
            return fail("Select one live object to change its activity");
        if (live->active() == active) return {};
        live->setActive(active);
        if (live->active() != active) return fail("Cannot change Play object activity");
        Action action(doc.edit, *live);
        action.active = active;
        remember(doc.edit, std::move(action));
        return {};
    }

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
        auto initial = current(*live, doc.catalog, field, *before);
        if (!initial) return fail(initial.error());
        if (auto status = assign(*live, doc, field, *after); !status) return status;
        Action action(selection, *live);
        auto* axis = field.transformAxis(live->transform());
        Value assigned = axis ? Value{*axis} : *after;
        stage(action, selection, field, std::move(*before), std::move(*after), std::move(*initial), std::move(assigned));
        remember(selection, std::move(action));
        return {};
    }

    // Snapshot only the authored properties of this component. Validate the
    // complete candidate before publishing the single review operation.
    Status captureFields(Document& doc, GameObject* live, std::string_view type) {
        auto& selection = doc.edit;
        auto* source = selection.object();
        auto* api = doc.catalog;
        if (!live || !source || selection.selectedIds.size() > 1 || !api || !api->validate)
            return fail("Select one live object to keep its fields");
        auto found = std::ranges::find(source->components, type, &Levels::Component::type);
        if (found == source->components.end() || found->fields.empty()) return fail("No component fields to keep");
        auto candidate = *found;
        Action action(selection, *live);
        for (auto& property : candidate.fields) {
            const auto field = InspectorField::component(candidate.type, property.name);
            if (!field.liveEditable()) return fail("This component cannot be kept during Play");
            auto before = field.read(selection);
            if (!before) return fail(before.error());
            if (property.text) {
                if (!api->currentText) return fail("Play module cannot read text");
                auto value = api->currentText(live, *found, property);
                if (value.contains('\0')) return fail("Invalid component text");
                stage(action, selection, field, std::move(*before), value);
                property.text = std::move(value);
            } else {
                if (!api->current) return fail("Play module cannot read numbers");
                property.value = api->current(live, *found, property);
                if (!std::isfinite(property.value)) return fail("Invalid component number");
                stage(action, selection, field, std::move(*before), property.value);
            }
        }
        if (auto ok = api->validate(candidate); !ok) return ok;
        remember(selection, std::move(action));
        return {};
    }

    // Keep Pose affects review only. A gizmo also supplies the initial pose,
    // so a gesture affects just its changed axes and undoes as a single step.
    Status capturePose(Document& doc, GameObject* live, const Transform* start = nullptr) {
        auto& selection = doc.edit;
        auto* source = selection.object();
        if (!source || !live || selection.selectedIds.size() > 1)
            return fail("Select one live object to keep its pose");
        auto t = live->transform();
        auto initial = start ? *start : t;
        auto authored = source->placement().transform();
        Action action(selection, *live);
        auto stage = [&](const InspectorField& field, double value) -> Status {
            const float from = *field.transformAxis(initial), to = *field.transformAxis(t);
            if (start && from == to) return {};
            auto before = field.read(selection);
            if (!before) return fail(before.error());
            // Retain the exact authored angle and scale on Reset. Converting
            // again can turn 270 degrees into -90 or round scale factors.
            if (to == *field.transformAxis(authored)) {
                this->stage(action, selection, field, *before, *before, from, to);
                return {};
            }
            auto after = field.number(selection, *before, value);
            if (!after) return fail(after.error());
            auto check = t;
            if (auto ok = field.writeTransform(check, selection.scene(), *source, *after); !ok) return ok;
            this->stage(action, selection, field, std::move(*before), std::move(*after), from, to);
            return {};
        };
        const bool spatial = source->spatial();
        auto position = [&](double v) { return spatial ? v * selection.scene().unitScale : std::round(v); };
        auto angle = [](double v) { return std::round(std::remainder(v, 360.)); };
        using F = InspectorField;
        if (auto ok = stage(F::positionX(), position(t.position.x)); !ok) return ok;
        if (auto ok = stage(F::positionY(), position(t.position.y)); !ok) return ok;
        if (auto ok = stage(F::rotationZ(), angle(t.rotation.z)); !ok) return ok;
        if (spatial) {
            if (auto ok = stage(F::positionZ(), position(t.position.z)); !ok) return ok;
            if (auto ok = stage(F::rotationX(), angle(t.rotation.x)); !ok) return ok;
            if (auto ok = stage(F::rotationY(), angle(t.rotation.y)); !ok) return ok;
            if (!source->parts.legacyCamera) {
                if (auto ok = stage(F::scaleX(), t.scale.x / (source->width * .01f)); !ok) return ok;
                if (auto ok = stage(F::scaleY(), t.scale.y / (source->height * .01f)); !ok) return ok;
                if (auto ok = stage(F::scaleZ(), t.scale.z / (source->depth * .01f)); !ok) return ok;
            }
        }
        remember(selection, std::move(action));
        return {};
    }

    Status apply(Document& doc) {
        if (std::ranges::none_of(changes_, &Change::selected)) {
            discard();
            return {};
        }
        auto candidate = doc.edit;
        auto& scenes = candidate.data.scenes;
        std::vector<bool> moved(scenes.size());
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
            if (change.field.placement()) moved[candidate.page] = true;
        }
        for (std::size_t i = 0; i < scenes.size(); ++i) {
            if (!moved[i]) continue;
            if (auto status = scenes[i].propagate(doc.edit.data.scenes[i]); !status) return status;
        }
        if (auto status = candidate.data.validate(validator(doc.catalog)); !status) return status;
        doc.store("Apply Play edits");
        doc.edit.data = std::move(candidate.data);
        discard();
        return {};
    }
};
}
