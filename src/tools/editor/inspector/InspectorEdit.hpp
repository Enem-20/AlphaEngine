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
    std::vector<Child> children_;
    std::optional<Value> original_, current_;

    Status captureChildren(const Scene& scene, int root) {
        const auto parentId = scene.objects[root].id;
        if (std::ranges::none_of(scene.objects, [&](const auto& object) { return object.parent == parentId; }))
            return {};
        Links links;
        if (auto status = links.resolve(scene.objects); !status) return status;
        for (const int index : links.branch(root)) {
            if (index == root) continue;
            const auto parent = links.parents[index];
            children_.push_back({index, parent, scene.objects[index].pose(),
                                 scene.objects[parent].placement().transform()});
        }
        return {};
    }
    void swapChildren(Scene& scene) {
        for (auto& child : children_) {
            auto& object = scene.objects[child.index];
            auto pose = object.pose();
            object.pose(child.original);
            child.original = pose;
        }
    }

  public:
    explicit InspectorEdit(InspectorField field) : field_(std::move(field)) {}
    const InspectorField& field() const { return field_; }

    template<class Input> Status preview(Document& doc, Input&& input) {
        auto& selection = doc.edit;
        auto value = field_.read(selection);
        if (!value) return fail(value.error());
        auto next = [&] {
            if constexpr (std::is_arithmetic_v<std::decay_t<Input>>)
                return field_.number(selection, *value, input);
            else
                return field_.text(selection, *value, std::forward<Input>(input));
        }();
        if (!next) return fail(next.error());
        const auto& before = original_ ? *original_ : *value;
        if (InspectorField::isImplicitZero(before, *next)) *next = before;
        if (*next == *value) return {};
        auto& scene = selection.scene();
        if (!original_) {
            if (field_.placement()) {
                if (auto status = captureChildren(scene, selection.index); !status)
                    return status;
            }
            original_ = *value;
        }
        if (auto status = field_.write(selection, *next); !status) return status;
        for (const auto& child : children_) {
            auto& object = scene.objects[child.index];
            object.pose(child.original);
            Scene::followChild(object, child.original, child.parentBefore,
                               scene.objects[child.parent].placement().transform());
        }
        current_ = std::move(*next);
        return {};
    }
    Status cancel(Document& doc) {
        if (!original_) return {};
        if (auto status = field_.write(doc.edit, *original_); !status) return status;
        swapChildren(doc.edit.scene());
        original_.reset();
        return {};
    }
    Result<bool> finish(Document& doc) {
        if (!original_ || current_ == original_) return false;
        if (auto valid = doc.edit.data.validate(validator(doc.catalog)); !valid) {
            if (auto restored = cancel(doc); !restored) return fail(restored.error());
            return fail(valid.error());
        }
        if (auto status = field_.write(doc.edit, *original_); !status) return fail(status.error());
        swapChildren(doc.edit.scene());
        doc.store("Edit " + field_.label());
        if (auto status = field_.write(doc.edit, *current_); !status) return fail(status.error());
        swapChildren(doc.edit.scene());
        original_.reset();
        return true;
    }
    template<class Input> static Result<bool> apply(Document& doc, InspectorField field, Input&& input) {
        InspectorEdit edit(std::move(field));
        if (auto status = edit.preview(doc, std::forward<Input>(input)); !status) return fail(status.error());
        return edit.finish(doc);
    }
};
}
