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
    void components(Object& next, const Object& old, const Object& local) {
        for (auto& c : local.components)
            if (suppressed(c.type)) std::erase(next.originOverrides, "removed:" + c.type);
        std::erase_if(next.components, [&](const auto& component) { return suppressed(component.type); });
        for (auto& base : old.components) {
            auto found = std::ranges::find(local.components, base.type, &Component::type);
            auto incoming = std::ranges::find(next.components, base.type, &Component::type);
            if (found == local.components.end()) {
                if (!suppressed(base.type)) next.originOverrides.push_back("removed:" + base.type);
                if (incoming != next.components.end()) next.components.erase(incoming);
                continue;
            }
            if (incoming == next.components.end()) {
                if (remember("material:" + base.type, found->material != base.material, false) ||
                    std::ranges::any_of(next.originOverrides, [prefix = "field:" + base.type + ":"](auto& key) {
                        return key.starts_with(prefix);
                    }) ||
                    !std::ranges::equal(found->fields, base.fields, [](auto& a, auto& b) {
                        return a.name == b.name && a.value == b.value;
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
                              prior == base.fields.end() || prior->value != value.value,
                              field != incoming->fields.end() && field->value == value.value))
                    continue;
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
                if (placement && root)
                    next.*member = local.*member;
                else
                    mergeValue(key, next.*member, old.*member, local.*member);
            }
        }
        if (!old.components.empty() || !local.components.empty() || !next.originOverrides.empty())
            components(next, old, local);
    }
};
}
