#pragma once
#include "Project.hpp"

namespace Editor {
class OriginOverrides {
    using Component = Object::Component;
    Object& next_;
    bool keep(std::string_view key, bool changed) {
        if (std::ranges::find(next_.originOverrides, key) != next_.originOverrides.end()) return true;
        if (changed) next_.originOverrides.emplace_back(key);
        return changed;
    }
    void components(Object& next, const Object& old, const Object& local) {
        for (auto& base : old.components) {
            auto found = std::ranges::find(local.components, base.type, &Component::type);
            auto incoming = std::ranges::find(next.components, base.type, &Component::type);
            if (found == local.components.end()) {
                if (incoming != next.components.end()) next.components.erase(incoming);
                continue;
            }
            if (incoming == next.components.end()) {
                if (keep("material:" + base.type, found->material != base.material) ||
                    std::ranges::any_of(next.originOverrides, [prefix = "field:" + base.type + ":"](auto& key) {
                        return key.starts_with(prefix);
                    }) ||
                    !std::ranges::equal(found->fields, base.fields, [](auto& a, auto& b) {
                        return a.name == b.name && a.value == b.value;
                    }))
                    next.components.push_back(*found);
                continue;
            }
            if (keep("material:" + base.type, found->material != base.material))
                incoming->material = found->material;
            std::erase_if(incoming->fields, [&](const auto& value) {
                auto matches = [&](const auto& item) { return item.name == value.name; };
                return std::ranges::any_of(base.fields, matches) &&
                       std::ranges::none_of(found->fields, matches);
            });
            for (auto& value : found->fields) {
                auto match = [&](auto& f) { return f.name == value.name; };
                auto prior = std::ranges::find_if(base.fields, match);
                if (!keep("field:" + base.type + ":" + value.name,
                          prior == base.fields.end() || prior->value != value.value))
                    continue;
                auto field = std::ranges::find_if(incoming->fields, match);
                if (field == incoming->fields.end())
                    incoming->fields.push_back(value);
                else
                    field->value = value.value;
            }
        }
        for (auto& c : local.components)
            if (std::ranges::find(old.components, c.type, &Component::type) == old.components.end()) {
                auto field = std::ranges::find(next.components, c.type, &Component::type);
                if (field == next.components.end())
                    next.components.push_back(c);
                else
                    *field = c;
            }
    }
  public:
    explicit OriginOverrides(Object& next) : next_(next) {}
    void merge(const Object& old, const Object& local, bool root) {
        auto& next = next_;
        next.originOverrides = local.originOverrides;
        auto copy = [&](std::string_view key, auto member) {
            if (keep(key, old.*member != local.*member)) next.*member = local.*member;
        };
        copy("role", &Object::role);
        copy("name", &Object::name);
        copy("material", &Object::material);
        copy("color", &Object::color);
        copy("model", &Object::model);
        copy("width", &Object::width);
        copy("height", &Object::height);
        copy("depth", &Object::depth);
        auto transform = [&](std::string_view key, auto member) {
            if (root)
                next.*member = local.*member;
            else
                copy(key, member);
        };
        transform("x", &Object::x);
        transform("y", &Object::y);
        transform("z", &Object::z);
        transform("rx", &Object::rx);
        transform("ry", &Object::ry);
        transform("rz", &Object::rz);
        transform("scaleX", &Object::scaleX);
        transform("scaleY", &Object::scaleY);
        transform("scaleZ", &Object::scaleZ);
        components(next, old, local);
    }
};
}
