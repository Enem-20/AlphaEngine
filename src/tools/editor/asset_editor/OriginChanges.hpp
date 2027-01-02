#pragma once
#include "OriginLibrary.hpp"
#include "InspectorNumber.hpp"

namespace Editor {
// Scene overrides are relative to the outermost definition, including overrides
// authored by its nested Origins. Placement of the outer instance stays local.
class OriginChanges {
    using Schema = Authoring::SceneSchema;
    using Form = Object::DocumentForm;
    using Component = Object::Component;
    using Property = decltype(Component::fields)::value_type;

  public:
    enum class Kind { Name, Component, Material, Field };
    struct Entry {
        Kind kind;
        std::string type, field, local, inherited;
        std::string title() const {
            if (kind == Kind::Name) return "Name";
            if (kind == Kind::Component) return type;
            return type + "." + (kind == Kind::Material ? "material" : field);
        }
        bool operator==(const Entry&) const = default;
    };

  private:
    std::vector<Entry> entries_;
    Form original_;
    bool placement_{};
    std::string owner_;
    std::uint64_t revision_{};
    int page_{}, id_{};

    static Form expanded(const Object& value) {
        auto form = value.documentForm();
        for (auto& c : form.components)
            if (value.builtIn(c.type)) {
                c.fields.clear();
                Form::write(value, c, true);
            }
        return form;
    }
    static std::string text(const Property& property) {
        return property.text ? *property.text : InspectorNumber::text(property.value);
    }
    // The merger stores simple renderer keys until components are added or removed.
    // Accept either spelling so that a pinned, currently equal value can be released.
    static bool matches(std::string_view key, const Entry& entry, const Object& object) {
        const auto& type = entry.type;
        const auto& field = entry.field;
        switch (entry.kind) {
        case Kind::Name: return key == "name";
        case Kind::Component:
            return key == "removed:" + type || key == "material:" + type ||
                   key.starts_with("field:" + type + ":");
        case Kind::Material:
            return key == "material:" + type || (object.builtIn(type) && key == "material");
        case Kind::Field:
            return key == "field:" + type + ":" + field ||
                   (object.builtIn(type) && (key == field || (field == "shape" && key == "role")));
        }
        return false;
    }
    void compare(const Object& selected) {
        auto add = [&](Entry entry, bool changed) {
            if (changed || std::ranges::any_of(selected.originOverrides, [&](const auto& key) {
                    return matches(key, entry, selected);
                })) entries_.push_back(std::move(entry));
        };
        const auto local = expanded(selected);
        add({Kind::Name, {}, {}, local.name, original_.name}, local.name != original_.name);
        for (auto& current : local.components) {
            const auto& type = current.type;
            if (!placement_ && Schema::transform(type)) continue;
            auto base = std::ranges::find(original_.components, type, &Component::type);
            if (base == original_.components.end()) {
                add({Kind::Component, type, {}, "Added", "Absent"}, true);
                continue;
            }
            add({Kind::Material, type, {}, current.material, base->material}, current.material != base->material);
            for (auto& field : current.fields) {
                auto old = std::ranges::find(base->fields, field.name, &Property::name);
                bool absent = old == base->fields.end();
                add({Kind::Field, type, field.name, text(field), absent ? "Absent" : text(*old)},
                    absent || field != *old);
            }
            for (auto& field : base->fields)
                if (std::ranges::find(current.fields, field.name, &Property::name) == current.fields.end())
                    add({Kind::Field, type, field.name, "Absent", text(field)}, true);
        }
        for (auto& base : original_.components)
            if (std::ranges::find(local.components, base.type, &Component::type) == local.components.end())
                add({Kind::Component, base.type, {}, "Removed", "Present"}, true);
    }
    static void restore(auto& current, const auto& original, const auto& key, auto member) {
        auto now = std::ranges::find(current, key, member);
        auto old = std::ranges::find(original, key, member);
        if (old == original.end()) {
            if (now != current.end()) current.erase(now);
        } else if (now == current.end()) {
            auto index = std::min<std::size_t>(old - original.begin(), current.size());
            current.insert(current.begin() + index, *old);
        } else *now = *old;
    }
    static Status copyEntry(Object& object, const Entry& change, const Form& source) {
        std::erase_if(object.originOverrides, [&](auto& key) { return matches(key, change, object); });
        if (change.kind == Kind::Name) {
            object.name = source.name;
            return {};
        }
        auto local = expanded(object);
        if (change.kind == Kind::Component) {
            restore(local.components, source.components, change.type, &Component::type);
        } else {
            auto current = std::ranges::find(local.components, change.type, &Component::type);
            auto base = std::ranges::find(source.components, change.type, &Component::type);
            if (current == local.components.end() || base == source.components.end())
                return fail("Origin component changed. Refresh the list.");
            if (change.kind == Kind::Material) current->material = base->material;
            else restore(current->fields, base->fields, change.field, &Property::name);
            if (object.builtIn(change.type)) {
                if (change.kind == Kind::Material) object.material = current->material;
                else if (!Form::read(object, *current)) return fail("Invalid inherited value");
                return {};
            }
        }
        // Avoid normalizing unrelated data (e.g. legacy camera fields) on a local edit.
        if (!Schema::renderer(change.type) && !(object.parts.legacyCamera && change.type == "Camera3D")) {
            const auto custom = std::span(local.components).subspan(object.renderable() ? 2 : 1);
            restore(object.components, custom, change.type, &Component::type);
            return {};
        }
        return object.readDocumentForm(std::move(local));
    }

  public:
    const auto& entries() const { return entries_; }
    const auto& owner() const { return owner_; }
    static Result<OriginChanges> inspect(Document& doc, Scene* definition = nullptr) {
        auto& edit = doc.edit;
        auto* selected = edit.object();
        if (!selected || !selected->originNode) return fail("Select a linked Origin object");
        const auto& scene = edit.scene();
        Links links;
        if (auto status = links.resolve(scene.objects); !status) return fail(status.error());
        int root = edit.index;
        while (root >= 0 && (scene.objects[root].origin.empty() || !scene.objects[root].originPath.empty()))
            root = links.parents[root];
        if (root < 0) return fail("Missing outer Origin");
        OriginChanges changes;
        changes.revision_ = doc.revision();
        changes.page_ = edit.page;
        changes.id_ = selected->id;
        changes.owner_ = scene.objects[root].origin;
        auto asset = OriginLibrary(doc).load(changes.owner_);
        if (!asset) return fail(asset.error());
        const auto source = asset->indexOf(selected->originNode);
        if (source < 0 || (source == 0) != (root == edit.index) ||
            scene.objects[root].originNode != asset->objects.front().id)
            return fail("Missing Origin node");
        auto base = asset->objects[source];
        if (base.spatial() != selected->spatial()) return fail("Origin transform type changed");
        int parent = links.parents[edit.index];
        int original = asset->indexOf(base.parent);
        if (original >= 0 && parent >= 0 && scene.objects[parent].originNode == base.parent) {
            OriginMerge::follow(base, asset->objects[original], scene.objects[parent]);
            changes.placement_ = true;
        }
        changes.original_ = expanded(base);
        changes.compare(*selected);
        if (definition) *definition = std::move(*asset);
        return changes;
    }
    static bool publishable(const Entry& change) {
        // Child coordinates are in the instance's parent space. A single
        // displayed axis need not correspond to one axis in the definition.
        return !Schema::transform(change.type);
    }
  private:
    enum class Operation { Revert, Apply, RevertComponent };
    Status update(Document& doc, const Entry& change, Operation op) const {
        const bool publish = op == Operation::Apply;
        const bool component = op == Operation::RevertComponent;
        const auto* object = doc.edit.object();
        if (!object || doc.edit.page != page_ || object->id != id_ || doc.revision() != revision_)
            return fail("Selection changed. Refresh the list.");
        Scene before;
        auto latest = inspect(doc, publish ? &before : nullptr);
        if (!latest) return fail(latest.error());
        if (latest->owner_ != owner_ || !std::ranges::contains(latest->entries_, change) ||
            (component && (change.type.empty() || latest->entries_ != entries_)) ||
            latest->original_.name != original_.name ||
            !std::ranges::equal(latest->original_.components, original_.components, [](const auto& a, const auto& b) {
                return a.type == b.type && a.material == b.material && a.fields == b.fields;
            }))
            return fail("Override changed. Refresh the list.");
        if (publish && !publishable(change)) return fail("Edit placement in the Origin view");
        // Restore just this override in the pending scene before merging.
        // Otherwise the merger pins a local override equal to the new default.
        auto next = doc.edit;
        if (component) {
            // Several fields can form one constraint. Validate and propagate
            // only the complete result, with a single history entry.
            for (const auto& entry : entries_)
                if (entry.type == change.type)
                    if (auto s = copyEntry(*next.object(), entry, latest->original_); !s) return s;
        } else if (auto status = copyEntry(*next.object(), change, latest->original_); !status) return status;
        if (auto status = next.scene().propagate(doc.edit.scene()); !status) return status;
        if (publish) {
            int node = before.indexOf(object->originNode);
            if (node < 0) return fail("Missing Origin node");
            auto after = before;
            if (auto status = copyEntry(after.objects[node], change, expanded(*object)); !status) return status;
            if (auto status = after.propagate(before); !status) return status;
            return OriginLibrary(doc).publish(owner_, before, after, std::move(next), 0);
        }
        if (auto status = next.data.validate(validator(doc.catalog)); !status) return status;
        doc.store("Revert " + (component ? change.type : change.title()));
        doc.edit = std::move(next);
        return {};
    }
  public:
    Status revert(Document& doc, const Entry& change) const { return update(doc, change, Operation::Revert); }
    Status apply(Document& doc, const Entry& change) const { return update(doc, change, Operation::Apply); }
    Status revertComponent(Document& doc, const Entry& change) const {
        return update(doc, change, Operation::RevertComponent);
    }
};
}
