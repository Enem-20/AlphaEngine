#pragma once
#include "Project.hpp"
#include <Alpha/Contracts/Reflection.hpp>

namespace Editor {
class OriginOverrides {
    using Component = Object::Component;
    Object& next_;
    bool remember(std::string_view key, bool different, bool converged) {
        auto& keys = next_.originOverrides;
        auto saved = std::ranges::find(keys, key);
        bool override = different || saved != keys.end();
        if (different) {
            if (converged && saved == keys.end()) keys.emplace_back(key);
            if (!converged && saved != keys.end()) keys.erase(saved);
        } else if (saved != keys.end() && !converged)
            keys.erase(saved);
        return override;
    }
    void mergeValue(std::string_view key, auto& incoming, const auto& old, const auto& local) {
        bool different = old != local;
        if (!different && next_.originOverrides.empty()) return;
        if (remember(key, different, incoming == local)) incoming = local;
    }
    bool suppressed(std::string_view type) const {
        return std::ranges::any_of(next_.originOverrides, [&](std::string_view key) {
            return key.starts_with("removed:") && key.substr(8) == type;
        });
    }
    void components(auto& next, const auto& old, const auto& local) {
        for (auto& c : local.components)
            if (suppressed(c.type)) std::erase(next_.originOverrides, "removed:" + c.type);
        std::erase_if(next.components, [&](const auto& component) { return suppressed(component.type); });
        for (auto& base : old.components) {
            auto found = std::ranges::find(local.components, base.type, &Component::type);
            auto incoming = std::ranges::find(next.components, base.type, &Component::type);
            if (found == local.components.end()) {
                if (!suppressed(base.type)) next_.originOverrides.push_back("removed:" + base.type);
                if (incoming != next.components.end()) next.components.erase(incoming);
                continue;
            }
            if (incoming == next.components.end()) {
                if (remember("material:" + base.type, found->material != base.material, false) ||
                    std::ranges::any_of(next_.originOverrides, [prefix = "field:" + base.type + ":"](auto& key) {
                        return key.starts_with(prefix);
                    }) ||
                    !std::ranges::equal(found->fields, base.fields, [](auto& a, auto& b) {
                        return a == b;
                    }))
                    next.components.push_back(*found);
                continue;
            }
            mergeValue("material:" + base.type, incoming->material, base.material, found->material);
            std::erase_if(incoming->fields, [&](const auto& value) {
                auto matches = [&](const auto& item) { return item.name == value.name; };
                return std::ranges::any_of(base.fields, matches) &&
                       std::ranges::none_of(found->fields, matches);
            });
            for (auto& value : found->fields) {
                auto match = [&](auto& f) { return f.name == value.name; };
                auto prior = std::ranges::find_if(base.fields, match);
                auto field = std::ranges::find_if(incoming->fields, match);
                if (!remember("field:" + base.type + ":" + value.name,
                              prior == base.fields.end() || *prior != value,
                              field != incoming->fields.end() && *field == value))
                    continue;
                if (field == incoming->fields.end())
                    incoming->fields.push_back(value);
                else
                    *field = value;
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
    static auto expanded(const Object& o) {
        auto form = o.documentForm();
        form.components.erase(form.components.begin());
        if (o.renderable()) {
            auto& shape = form.components.front();
            shape.fields.clear();
            Object::DocumentForm::write(o, shape, true);
        }
        return form;
    }
    Status renderers(const Object& old, const Object& local) {
        const auto& type = old.rendererType();
        if (!type.empty())
            for (auto& key : next_.originOverrides) {
                if (key == "material") key = "material:" + type;
                else if (key == "role") key = "field:" + type + ":shape";
                else if (key == "color" || key == "width" || key == "height" || key == "depth" || key == "model")
                    key = "field:" + type + ":" + key;
            }
        auto form = expanded(next_);
        components(form, expanded(old), expanded(local));
        auto& pose = form.components.emplace_back(next_.transformType());
        Object::DocumentForm::write(next_, pose);
        form.originOverrides = next_.originOverrides;
        Object merged;
        if (auto status = merged.readDocumentForm(std::move(form)); !status) return status;
        next_ = std::move(merged);
        return {};
    }
  public:
    explicit OriginOverrides(Object& next) : next_(next) {}
    Status merge(const Object& old, const Object& local, bool root) {
        auto& next = next_;
        next.originOverrides = local.originOverrides;
        const bool composed = old.parts != next.parts || old.parts != local.parts ||
                              old.extraPrimitive() || local.extraPrimitive() || next.extraPrimitive() ||
                              std::ranges::any_of(next.originOverrides, [](const auto& key) {
                                  return key.contains(":Primitive3D") || key.contains(":MeshRenderer") ||
                                         key.contains(":Rectangle");
                              });
        using namespace std::meta;
        static constexpr auto fields = std::define_static_array(
            nonstatic_data_members_of(^^Object, access_context::unprivileged()));
        template for (constexpr auto field : fields) {
            constexpr auto member = &[:field:];
            constexpr std::string_view key = std::define_static_string(identifier_of(field));
            using Value = std::remove_cvref_t<decltype(next.*member)>;
            if constexpr ((std::is_arithmetic_v<Value> || std::same_as<Value, std::string>) &&
                          key != "id" && key != "origin" && key != "originNode") {
                constexpr bool placement = key == "parent" || key == "x" || key == "y" || key == "z" ||
                                           key == "rx" || key == "ry" || key == "rz" || key.starts_with("scale");
                constexpr bool geometry = key == "material" ||
                                          key == "width" || key == "height" || key == "depth" || key == "model" ||
                                          key == "color";
                if (composed && geometry) continue;
                if (placement && root)
                    next.*member = local.*member;
                else
                    mergeValue(key, next.*member, old.*member, local.*member);
            }
        }
        if (composed) return renderers(old, local);
        if (!old.components.empty() || !local.components.empty() || !next.originOverrides.empty())
            components(next, old, local);
        return {};
    }
};
}
