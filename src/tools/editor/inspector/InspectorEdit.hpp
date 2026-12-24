#pragma once

#include "InspectorField.hpp"

namespace Editor {
class InspectorEdit {
    using Value = InspectorField::Value;
    InspectorField field_;
    struct Child {
        int index, parent;
        Object::Pose original;
        Scene::Transform parentBefore;
    };
    struct Target {
        int id;
        Value original, current;
        std::vector<Child> children;
    };
    std::vector<Target> targets_;
    std::vector<int> selectionIds_;

    Status captureChildren(const Scene& scene, int root, const std::vector<int>& selected,
                           std::vector<Child>& children) {
        const auto parentId = scene.objects[root].id;
        if (std::ranges::none_of(scene.objects, [&](const auto& object) { return object.parent == parentId; }))
            return {};
        Links links;
        if (auto status = links.resolve(scene.objects); !status) return status;
        for (const int index : links.branch(root)) {
            if (index == root) continue;
            bool selectedAncestor = false;
            for (int parent = links.parents[index]; parent != root && parent >= 0; parent = links.parents[parent])
                selectedAncestor |= std::ranges::find(selected, parent) != selected.end();
            if (selectedAncestor || std::ranges::find(selected, index) != selected.end())
                continue;
            const auto parent = links.parents[index];
            children.push_back({index, parent, scene.objects[index].pose(),
                                scene.objects[parent].placement().transform()});
        }
        return {};
    }
    static void swapChildren(Scene& scene, Target& target) {
        for (auto& child : target.children) {
            auto& object = scene.objects[child.index];
            auto pose = object.pose();
            object.pose(child.original);
            child.original = pose;
        }
    }
    Status applyChildren(Scene& scene, Target& target) {
        for (const auto& child : target.children) {
            auto& object = scene.objects[child.index];
            object.pose(child.original);
            Scene::followChild(object, child.original, child.parentBefore,
                               scene.objects[child.parent].placement().transform());
        }
        return {};
    }
    std::vector<int> selectionIds(const Selection& selection, const std::vector<int>& indices) const {
        std::vector<int> ids;
        ids.reserve(indices.size());
        for (int index : indices)
            ids.push_back(selection.data.scenes[selection.page].objects[index].id);
        return ids;
    }

  public:
    explicit InspectorEdit(InspectorField field) : field_(std::move(field)) {}
    const InspectorField& field() const { return field_; }

    template<class Input> Status preview(Document& doc, Input&& input) {
        auto& selection = doc.edit;
        auto indices = selection.selection();
        if (indices.empty())
            return fail("Select an object first");
        auto ids = selectionIds(selection, indices);
        if (!selectionIds_.empty() && ids != selectionIds_)
            return fail("Selection changed during inspector edit");
        const int active = selection.index;
        auto abort = [&](Status error) {
            selection.index = active;
            if (!targets_.empty()) {
                auto restored = cancel(doc);
                if (!restored)
                    return restored;
            }
            return error;
        };
        for (std::size_t position = 0; position < indices.size(); ++position) {
            const int index = indices[position];
            selection.index = index;
            auto value = field_.read(selection);
            if (!value)
                return abort(fail(value.error()));
            auto found = std::ranges::find(targets_, ids[position], &Target::id);
            const Value& original = found == targets_.end() ? *value : found->original;
            auto next = [&] {
                if constexpr (std::is_arithmetic_v<std::decay_t<Input>>)
                    return field_.number(selection, *value, input);
                else
                    return field_.text(selection, *value, input);
            }();
            if (!next)
                return abort(fail(next.error()));
            if (InspectorField::isImplicitZero(original, *next))
                *next = original;
            if (*next == *value)
                continue;
            if (found == targets_.end()) {
                Target target{ids[position], *value, *next, {}};
                if (field_.placement())
                    if (auto status = captureChildren(selection.scene(), index, indices, target.children); !status) {
                        return abort(std::move(status));
                    }
                targets_.push_back(std::move(target));
                found = std::prev(targets_.end());
                if (selectionIds_.empty())
                    selectionIds_ = ids;
            }
            if (auto status = field_.write(selection, *next); !status)
                return abort(std::move(status));
            found->current = *next;
            if (auto status = applyChildren(selection.scene(), *found); !status)
                return abort(std::move(status));
            if (found->current == found->original) {
                targets_.erase(found);
                if (targets_.empty())
                    selectionIds_.clear();
            }
        }
        selection.index = active;
        return {};
    }
    Status cancel(Document& doc) {
        if (targets_.empty()) return {};
        auto& selection = doc.edit;
        const int active = selection.index;
        for (auto& target : targets_) {
            selection.index = selection.scene().indexOf(target.id);
            if (selection.index < 0) {
                selection.index = active;
                return fail("Inspector target no longer exists");
            }
            if (auto status = field_.write(selection, target.original); !status) {
                selection.index = active;
                return status;
            }
            swapChildren(selection.scene(), target);
        }
        selection.index = active;
        targets_.clear();
        selectionIds_.clear();
        return {};
    }
    Result<bool> finish(Document& doc) {
        if (targets_.empty()) return false;
        if (auto valid = doc.edit.data.validate(validator(doc.catalog)); !valid) {
            if (auto restored = cancel(doc); !restored) return fail(restored.error());
            return fail(valid.error());
        }
        auto& selection = doc.edit;
        const int active = selection.index;
        for (auto& target : targets_) {
            selection.index = selection.scene().indexOf(target.id);
            if (selection.index < 0) {
                selection.index = active;
                return fail("Inspector target no longer exists");
            }
            if (auto status = field_.write(selection, target.original); !status) {
                selection.index = active;
                return fail(status.error());
            }
            swapChildren(selection.scene(), target);
        }
        selection.index = active;
        doc.store("Edit " + field_.label());
        for (auto& target : targets_) {
            selection.index = selection.scene().indexOf(target.id);
            if (auto status = field_.write(selection, target.current); !status) {
                selection.index = active;
                return fail(status.error());
            }
            swapChildren(selection.scene(), target);
        }
        selection.index = active;
        targets_.clear();
        selectionIds_.clear();
        return true;
    }
    template<class Input> static Result<bool> apply(Document& doc, InspectorField field, Input&& input) {
        InspectorEdit edit(std::move(field));
        if (auto status = edit.preview(doc, std::forward<Input>(input)); !status) return fail(status.error());
        return edit.finish(doc);
    }
};
}
