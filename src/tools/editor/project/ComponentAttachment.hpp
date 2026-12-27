#pragma once

#include "Project.hpp"

namespace Editor {
struct ComponentAttachment {
    using Component = Alpha::Engine::Levels::Component;
    enum class Check { Available, Duplicate, Forbidden };

    static Check check(const Document& doc, const Object& object, const Component& entry) {
        if (std::ranges::find(object.components, entry.type, &Component::type) != object.components.end())
            return Check::Duplicate;
        if (entry.type.empty() || (entry.type == "Camera3D" && object.role != "Camera") ||
            (entry.type == "RigidBody2D" && object.spatial()) ||
            (entry.type == "RigidBody3D" && (!object.spatial() || object.role == "Camera")) ||
            (doc.catalog && !doc.catalog->allow(entry, object.components)))
            return Check::Forbidden;
        return Check::Available;
    }
    static Status apply(Document& doc, Object& object, const Component& entry) {
        switch (check(doc, object, entry)) {
        case Check::Duplicate: return fail("Already attached: " + entry.type);
        case Check::Forbidden: return fail("Cannot attach " + entry.type + " to " + object.name);
        case Check::Available: break;
        }
        if (auto validate = validator(doc.catalog))
            if (auto status = validate(entry); !status) return status;
        doc.store("Add " + entry.type);
        object.components.push_back(entry);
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
