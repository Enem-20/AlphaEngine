#pragma once
#include "AssetRelinker.hpp"
#include "Project.hpp"
#include <functional>

namespace Editor {
class SceneReferenceEdits {
    const AssetRelinker& links_;
    std::map<std::string, const ProjectChange*, std::less<>> changes_;
    std::vector<std::pair<std::string*, std::string>> updates_;
    std::vector<std::function<void()>> keys_;
    Status status_;
    bool indexChanged_{};

    void replace(std::string& field, std::string next) {
        if (next != field) updates_.emplace_back(&field, std::move(next));
    }

public:
    SceneReferenceEdits(const AssetRelinker& links, const std::filesystem::path& root,
                        std::span<const ProjectChange> changes) : links_(links) {
        for (const auto& change : changes) {
            auto key = change.path.lexically_relative(root).generic_u8string();
            changes_.emplace(std::string(key.begin(), key.end()), &change);
        }
    }
    Status prepare(Document& document) {
        document.visitAssets(*this);
        return status_;
    }
    void accept(Document& document) {
        for (auto& [field, next] : updates_) *field = std::move(next);
        for (auto& rename : keys_) rename();
        document.assetsRelocated(indexChanged_);
    }
    void savedSource(std::string_view path, std::string& data) {
        if (!status_ || data.empty()) return;
        if (auto it = changes_.find(path); it != changes_.end()) {
            if (it->second->before == data) {
                indexChanged_ |= path == "assets/scenes.json";
                replace(data, it->second->after);
                return;
            }
        } else {
            auto next = links_.rewriteChanged(path, data);
            if (next && !*next) return;
        }
        status_ = fail("Reload before relocating assets. File changed on disk: " + std::string(path));
    }
    void source(std::string_view path, std::string& data) {
        if (!status_ || data.empty()) return;
        auto next = links_.rewriteChanged(path, data);
        if (!next) status_ = fail(next.error());
        else if (*next) replace(data, std::move(**next));
    }
    void reference(std::string& value) {
        if (!status_ || value.empty() || value.find_first_of("./") == value.npos) return;
        auto next = links_.rewriteReference("assets/scenes.json", value);
        if (!next) status_ = fail(next.error());
        else replace(value, std::move(*next));
    }
    void components(auto& list) {
        for (auto& component : list) {
            reference(component.material);
            reference(component.type);
            for (auto& field : component.fields)
                if (field.text && !AssetRelinker::isLabel(field.name)) reference(*field.text);
        }
    }
    void overrides(auto& list) {
        for (auto& value : list) reference(value);
    }
    void origins(auto& entries) {
        for (auto& [key, data] : entries) {
            const auto path = "assets/origins/" + key;
            if constexpr (requires { data.initial; data.saved; }) {
                source(path, data.initial);
                savedSource(path, data.saved);
            } else source(path, data);
            auto next = links_.rewriteReference("assets/scenes.json", key);
            if (!next) status_ = fail(next.error());
            else if (*next != key) {
                if (entries.contains(*next)) {
                    status_ = fail("An Origin draft already uses " + *next);
                    return;
                }
                keys_.push_back([&entries, old = key, to = std::move(*next)] {
                    auto node = entries.extract(old);
                    node.key() = to;
                    entries.insert(std::move(node));
                });
            }
        }
    }
    void state(Selection& selection) {
        origins(selection.origins);
        for (auto& scene : selection.data.scenes)
            for (auto& object : scene.objects) {
                reference(object.origin);
                reference(object.model);
                reference(object.material);
                components(object.components);
                overrides(object.originOverrides);
            }
    }
};
}
