#pragma once

#include "PlayApi.hpp"
#include <algorithm>
#include <span>
#include <unordered_map>

namespace Editor {
// Apply the final scene IDs after all selected branches have been copied.
// Unresolved IDs and references outside the copied set retain their values.
inline void remapObjectReferences(auto& scene, std::size_t firstCopy, const std::unordered_map<int, int>& copiedIds,
                                  std::span<const ComponentSource> sources) {
    if (copiedIds.empty() || sources.empty()) return;
    for (auto i = firstCopy; i < scene.objects.size(); ++i) {
        for (auto& component : scene.objects[i].components) {
            const auto source = std::ranges::find_if(sources, [&](const auto& entry) {
                return entry.value.type == component.type;
            });
            if (source == sources.end() || source->objectReferences.empty()) continue;
            for (auto& field : component.fields) {
                int id{};
                if (field.text || !std::ranges::contains(source->objectReferences, field.name) ||
                    !Alpha::Engine::Levels::assign(id, field.value) || id <= 0) continue;
                if (const auto found = copiedIds.find(id); found != copiedIds.end()) field.value = found->second;
            }
        }
    }
}
}
