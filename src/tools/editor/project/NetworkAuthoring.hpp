#pragma once

#include "PlayApi.hpp"
#include <algorithm>
#include <unordered_set>

namespace Editor {
struct NetworkAuthoring {
    using Component = PlayApi::Component;
    using Property = Alpha::Engine::Levels::Property;
    using Status = Alpha::Engine::Status;

    static const Component* find(const auto& object, std::string_view type) {
        const auto it = std::ranges::find(object.components, type, &Component::type);
        return it == object.components.end() ? nullptr : &*it;
    }
    static std::string_view required(const auto& object, std::string_view type) {
        if ((type == "NetworkTransform" || type == "NetworkAnimator" || type == "NetworkPrefab" ||
             type == "NetworkPrediction") && !find(object, "NetworkIdentity"))
            return "NetworkIdentity";
        if (type == "NetworkAnimator" && !find(object, "Animator")) return "Animator";
        if (type == "NetworkPrediction" && !find(object, "NetworkTransform")) return "NetworkTransform";
        return {};
    }
    static bool conflicts(const auto& object, std::string_view type) {
        if (type == "NetworkPrefab") return object.parent || find(object, "NetworkSession");
        return type == "NetworkSession" && find(object, "NetworkPrefab");
    }
    static std::string_view dependent(const auto& object, std::string_view type) {
        if (type == "NetworkIdentity" && find(object, "NetworkTransform")) return "NetworkTransform";
        if (type == "NetworkIdentity" && find(object, "NetworkPrefab")) return "NetworkPrefab";
        if (type == "NetworkTransform" && find(object, "NetworkPrediction")) return "NetworkPrediction";
        if ((type == "NetworkIdentity" || type == "Animator") && find(object, "NetworkAnimator"))
            return "NetworkAnimator";
        return {};
    }
    static unsigned id(const auto& object, const Component& identity) {
        const auto it = std::ranges::find(identity.fields, std::string_view("networkId"), &Property::name);
        unsigned value{};
        if (it != identity.fields.end() && (it->text || !Alpha::Engine::Levels::assign(value, it->value))) return 0;
        return value ? value : unsigned(object.id);
    }
    static std::string_view selected(const Component& identity) {
        const auto it = std::ranges::find(identity.fields, std::string_view("fields"), &Property::name);
        if (it == identity.fields.end() || !it->text) return {};
        return *it->text;
    }
    static void each(std::string_view fields, auto visit) {
        while (!fields.empty()) {
            const auto comma = fields.find(',');
            visit(fields.substr(0, comma));
            if (comma == fields.npos) break;
            fields.remove_prefix(comma + 1);
        }
    }
    static bool available(const auto& object, std::string_view path, auto lookup) {
        const auto type = path.substr(0, path.find('.'));
        const auto* source = lookup(type);
        return source && find(object, type) && std::ranges::contains(source->replicable, path);
    }
    static std::string edit(std::string_view fields, auto remove, std::string_view add = {}) {
        std::string next;
        auto append = [&](std::string_view name) {
            if (!next.empty()) next += ',';
            next += name;
        };
        each(fields, [&](auto name) { if (!remove(name)) append(name); });
        if (!add.empty()) append(add);
        return next;
    }
    static void detach(auto& object, std::string_view type) {
        auto identity = std::ranges::find(object.components, std::string_view("NetworkIdentity"), &Component::type);
        if (identity == object.components.end()) return;
        for (auto& field : identity->fields)
            if (field.name == "fields" && field.text)
                *field.text = edit(*field.text, [&](auto name) { return name.substr(0, name.find('.')) == type; });
    }

    static Status validate(const auto& scene, const PlayApi* catalog = nullptr) {
        using Alpha::Engine::fail;
        bool session{};
        std::vector<int> templates;
        std::unordered_set<unsigned> ids;
        std::vector<ComponentSource> schema;
        for (const auto& object : scene.objects) {
            for (const auto& component : object.components) {
                if (conflicts(object, component.type))
                    return fail("NetworkPrefab requires a root without NetworkSession: " + object.name);
                if (component.type == "NetworkSession") {
                    if (session) return fail("Only one NetworkSession is allowed per scene");
                    session = true;
                } else if (component.type == "NetworkIdentity") {
                    const auto key = id(object, component);
                    if (!key) return fail("Invalid network ID on " + object.name);
                    if (!ids.insert(key).second)
                        return fail("Duplicate network ID on " + object.name + ". Zero uses the scene object ID");
                    if (!catalog || !catalog->describe || selected(component).empty()) continue;
                    if (schema.empty()) catalog->describe(schema);
                    auto lookup = [&](auto type) -> const ComponentSource* {
                        for (const auto& source : schema) if (source.value.type == type) return &source;
                        return nullptr;
                    };
                    std::string_view missing;
                    each(selected(component), [&](auto name) {
                        if (!available(object, name, lookup)) missing = name;
                    });
                    if (!missing.empty())
                        return fail("Missing replicated field " + std::string(missing) + " on " + object.name);
                } else if (auto need = required(object, component.type); !need.empty())
                    return fail(component.type + " requires " + std::string(need) + " on " + object.name);
                if (component.type == "NetworkPrediction") {
                    const auto* pose = find(object, "NetworkTransform");
                    for (const auto& property : pose->fields)
                        if (property.name == "position" && !property.value)
                            return fail("Enable NetworkTransform.position for " + object.name);
                    unsigned player = 1;
                    for (const auto& property : component.fields)
                        if (property.name == "player" && !Alpha::Engine::Levels::assign(player, property.value))
                            return fail("Invalid prediction player on " + object.name);
                    if (!player || player > 8) return fail("NetworkPrediction requires a player from 1 to 8");
                }
                if (component.type == "NetworkPrefab") templates.push_back(int(&object - scene.objects.data()));
            }
        }
        if (!templates.empty()) {
            typename std::remove_cvref_t<decltype(scene)>::Links links;
            if (auto s = links.resolve(scene.objects); !s) return s;
            const auto owners = links.branchOwners(templates);
            for (int i : links.order) {
                if (owners[i] < 0) continue;
                const auto& object = scene.objects[i];
                if (find(object, "NetworkSession"))
                    return fail("NetworkSession must be outside prefab hierarchies: " + object.name);
                if (!find(object, "NetworkIdentity") && !ids.insert(unsigned(object.id)).second)
                    return fail("Duplicate prefab child network ID on " + object.name);
            }
        }
        return {};
    }
};
}
