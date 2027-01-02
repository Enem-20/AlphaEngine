#pragma once

#include "Project.hpp"

namespace Editor {
struct ComponentAttachment {
    using Component = Alpha::Engine::Levels::Component;
    enum class Check { Available, Duplicate, Forbidden, MissingDependency, SessionExists };

    static void removeRenderer(Document& doc, Object& object) {
        if (!object.renderable()) return;
        doc.store("Remove " + object.rendererType());
        detachRenderer(object);
    }

    static void detachRenderer(Object& object) {
        const bool spatial = object.spatial();
        object.selectRenderer("");
        object.width = object.height = spatial ? 100 : 1;
        object.depth = 100;
        object.color = "#ffffff";
        object.material.clear();
        object.model.clear();
        auto found = std::ranges::find(object.components, std::string_view("Primitive3D"), &Component::type);
        if (found != object.components.end()) {
            object.selectRenderer("Primitive3D");
            Object::DocumentForm::read(object, *found);
            object.material = std::move(found->material);
            object.components.erase(found);
        }
    }

    static Check check(const Document& doc, const Object& object, const Component& entry) {
        if (Authoring::SceneSchema::transform(entry.type)) return Check::Forbidden;
        if (Authoring::SceneSchema::renderer(entry.type)) {
            if (object.rendererType() == entry.type || (entry.type == "Primitive3D" && object.extraPrimitive()))
                return Check::Duplicate;
            if (object.parts.legacyCamera || object.spatial() == (entry.type == "Rectangle"))
                return Check::Forbidden;
            if (entry.type == "MeshRenderer" && (entry.fields.size() != 1 || !entry.fields.front().text ||
                !modelPath(*entry.fields.front().text))) return Check::Forbidden;
            return Check::Available;
        }
        if (std::ranges::find(object.components, entry.type, &Component::type) != object.components.end())
            return Check::Duplicate;
        if (!NetworkAuthoring::required(object, entry.type).empty()) return Check::MissingDependency;
        if (NetworkAuthoring::conflicts(object, entry.type)) return Check::Forbidden;
        if (entry.type == "NetworkSession")
            for (const auto& other : doc.edit.data.scenes[doc.edit.page].objects)
                if (NetworkAuthoring::find(other, entry.type)) return Check::SessionExists;
        if (!Authoring::SceneSchema::supports(object, entry.type)) return Check::Forbidden;
        if (entry.type.empty() || (entry.type == "Camera3D" && !object.spatial()) ||
            (entry.type == "RigidBody2D" && object.spatial()) ||
            (entry.type == "RigidBody3D" &&
             (!object.spatial() || object.parts.legacyCamera)) ||
            (doc.catalog && !doc.catalog->allow(entry, object.components)))
            return Check::Forbidden;
        return Check::Available;
    }
    static Status apply(Document& doc, Object& object, const Component& entry) {
        return attach(doc, object, entry, [&] { doc.store("Add " + entry.type); });
    }
    static Status attach(Document& doc, Object& object, const Component& entry, auto before) {
        switch (check(doc, object, entry)) {
        case Check::Duplicate: return fail("Already attached: " + entry.type);
        case Check::MissingDependency:
            return fail(entry.type + " requires " + std::string(NetworkAuthoring::required(object, entry.type)));
        case Check::SessionExists: return fail("Only one NetworkSession is allowed per scene");
        case Check::Forbidden: return fail("Cannot attach " + entry.type + " to " + object.name);
        case Check::Available: break;
        }
        if (Authoring::SceneSchema::renderer(entry.type)) {
            before();
            if (object.renderable()) {
                auto& shape = object.components.emplace_back("Primitive3D");
                if (entry.type == "Primitive3D") {
                    Object::DocumentForm::write(Authoring::ScenePrimitive{}, shape, true);
                    return {};
                }
                Object::DocumentForm::write(object, shape, true);
                shape.material = std::move(object.material);
                object.material.clear();
                object.width = object.height = object.depth = 100;
                object.color = "#ffffff";
            }
            object.selectRenderer(entry.type);
            if (entry.type == "Rectangle") {
                object.width = std::min(doc.edit.scene().canvasWidth, 48);
                object.height = std::min(doc.edit.scene().canvasHeight, 24);
            } else if (entry.type == "MeshRenderer") {
                object.model = *entry.fields.front().text;
            }
            return {};
        }
        if (auto validate = validator(doc.catalog))
            if (auto status = validate(entry); !status) return status;
        if (entry.type == "NetworkIdentity")
            for (const auto& other : doc.edit.scene().objects)
                if (const auto* identity = NetworkAuthoring::find(other, entry.type);
                    identity && NetworkAuthoring::id(other, *identity) == NetworkAuthoring::id(object, entry))
                    return fail("Duplicate network ID. Zero uses the scene object ID");
        before();
        object.components.push_back(entry);
        if (entry.type == "Camera3D" && object.parts.legacyCamera)
            std::erase_if(object.components.back().fields, [](const auto& field) { return field.name == "verticalFov"; });
        return {};
    }
};

struct PendingAttachment {
    std::string type;
    std::uint64_t revision{};
    int page{}, id{};

    static PendingAttachment capture(Document& doc, std::string type) {
        const auto* object = doc.edit.object();
        return object ? PendingAttachment{std::move(type), doc.revision(), doc.edit.page, object->id}
                      : PendingAttachment{};
    }
    Object* resolve(Document& doc) const {
        if (id <= 0 || doc.revision() != revision || page != doc.edit.page) return nullptr;
        auto& scene = doc.edit.scene();
        int index = scene.indexOf(id);
        return index < 0 ? nullptr : &scene.objects[index];
    }
};
}
