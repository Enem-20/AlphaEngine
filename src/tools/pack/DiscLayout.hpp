#pragma once
#include <map>
#include <set>

#include "Pack.hpp"

namespace pack {
class SceneTextureOrder {
    std::map<View, const Entry*> files_;
    std::map<std::string, View, std::less<>> textures_;
    std::map<View, unsigned> priorities_;
    std::set<View> visited_;

    static const auto* field(const Value& object, View key) {
        auto* value = object.find(key);
        return value ? value->getIf<std::string>() : nullptr;
    }

    static void each(const Value& object, View key, auto visit) {
        auto* value = object.find(key);
        if (auto* list = value ? value->getIf<Array>() : nullptr)
            for (auto& item : *list) visit(item);
    }

    void inspect(View file, auto visit) {
        auto it = files_.find(file);
        if (it == files_.end() || !visited_.insert(it->first).second) return;
        auto document = Codec{}.parse(read(it->second->path));
        if (document) visit(*document);
    }

    void record(const Value& object) {
        auto* name = field(object, "material");
        if (!name || name->empty()) return;
        inspect(*name, [&](const Value& material) {
            auto* texture = field(material, "texture");
            if (!texture) return;
            auto it = textures_.find(*texture);
            if (it != textures_.end()) priorities_.try_emplace(it->second, priorities_.size());
        });
    }

    void scene(const Value& document) {
        each(document, "objects", [&](const Value& object) {
            record(object);
            each(object, "components", [&](const Value& component) { record(component); });
        });
    }

public:
    explicit SceneTextureOrder(const std::vector<Entry>& entries) {
        for (const auto& e : entries) {
            if (e.name.ends_with(".amaterial")) {
                textures_.emplace(e.name, e.name);
                textures_.emplace(e.textureSource(), e.name);
            } else if (e.name == "scenes.json" || (e.name.starts_with("scenes/") && e.name.ends_with(".json")) ||
                       e.name.ends_with(".mat"))
                files_.emplace(e.name, &e);
        }
        inspect("scenes.json", [&](const Value& manifest) {
            each(manifest, "scenes", [&](const Value& item) {
                if (auto* path = item.getIf<std::string>())
                    inspect(*path, [&](const Value& document) { scene(document); });
            });
        });
    }

    std::pair<unsigned, std::uintmax_t> rank(const Entry& e) const {
        if (!e.name.ends_with(".amaterial")) return {2, 0};
        if (auto it = priorities_.find(e.name); it != priorities_.end()) return {0, it->second};
        return {1, e.size};
    }
};

inline void orderDiscPayload(std::vector<U32>& layout, const std::vector<Entry>& entries) {
    SceneTextureOrder order(entries);
    std::stable_sort(layout.begin(), layout.end(), [&](U32 a, U32 b) {
        return order.rank(entries[a]) < order.rank(entries[b]);
    });
}
}
