#pragma once
#include <Alpha/Json/Json.hpp>
#include <unordered_map>

namespace Alpha::Engine::Authoring {

// Console asset tools keep live placements only. Source order need not be
// topological and a descendant can have no network components of its own.
inline std::vector<bool> networkTemplates(const Json::Array& objects) {
    auto readId = [](const Json::Value& item, std::string_view key, std::size_t fallback) {
        if (const auto* field = item.find(key))
            if (auto* n = field->getIf<std::int64_t>(); n && *n >= 0) return std::size_t(*n);
        return fallback;
    };
    std::vector<bool> skipped(objects.size());
    std::vector<std::size_t> queue;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        const auto* components = objects[i].find("components");
        const auto* list = components ? components->getIf<Json::Array>() : nullptr;
        if (!list) continue;
        for (const auto& component : *list) {
            const auto* type = component.find("type");
            const auto* name = type ? type->getIf<std::string>() : nullptr;
            if (name && *name == "NetworkPrefab") {
                queue.push_back(i);
                skipped[i] = true;
                break;
            }
        }
    }
    if (queue.empty()) return skipped;
    std::unordered_multimap<std::size_t, std::size_t> children;
    for (std::size_t i = 0; i < objects.size(); ++i)
        if (auto parent = readId(objects[i], "parent", 0)) children.emplace(parent, i);
    for (std::size_t n = 0; n < queue.size(); ++n) {
        const auto i = queue[n];
        auto [it, end] = children.equal_range(readId(objects[i], "id", i + 1));
        for (; it != end; ++it) if (!skipped[it->second]) {
            skipped[it->second] = true;
            queue.push_back(it->second);
        }
    }
    return skipped;
}
}
