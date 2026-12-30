#pragma once
#include "EditorProject.hpp"

#include "OriginMerge.hpp"
#include "SceneEdits.hpp"
#include <Alpha/Engine/Authoring/Origin.hpp>
#include <ranges>

namespace Editor {
class OriginLibrary {
    using Asset = Authoring::Origin<LevelFormat>;
    using Names = Asset::Names;
    struct Revision {
        Scene before, after;
    };
    Document& doc_;
    std::map<std::string, Names> parents_;
    std::map<std::string, Revision> updates_;

    Result<Scene> read(const std::string& name) {
        auto bytes = doc_.origin(name);
        if (!bytes) return fail(bytes.error());
        return Asset::decode(*bytes, validator(doc_.catalog));
    }
    Status index(const std::string& name, const std::string& bytes) {
        if (!bytes.contains(".origin.json") && !bytes.contains("\\u")) return {};
        auto decoded = Alpha::Json::Codec{}.parse(bytes);
        auto* items = decoded ? decoded->find("objects") : nullptr;
        auto* objects = items ? items->getIf<Alpha::Json::Array>() : nullptr;
        if (!objects) return fail("Cannot inspect Origin: " + name);
        std::unordered_set<std::string> direct;
        for (const auto& item : *objects) {
            auto* link = item.find("origin");
            auto* key = link ? link->getIf<std::string>() : nullptr;
            if (!key || key->empty()) continue;
            auto* path = item.find("originPath");
            if (path && path->getIf<Alpha::Json::Array>() && !path->getIf<Alpha::Json::Array>()->empty()) continue;
            if (direct.insert(*key).second) parents_[*key].push_back(name);
        }
        return {};
    }
    Status discover(const std::string& edited) {
        namespace fs = std::filesystem;
        const auto root = doc_.path().parent_path() / "origins";
        std::error_code ec;
        for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
            auto status = it->symlink_status(ec);
            if (ec) break;
            if (!fs::is_regular_file(status)) continue;
            auto path = it->path().lexically_relative(root).generic_u8string();
            std::string name(path.begin(), path.end());
            if (name == edited || !originName(name)) continue;
            if (auto draft = doc_.edit.origins.find(name); draft != doc_.edit.origins.end()) {
                if (auto result = index(name, draft->second); !result) return result;
            } else {
                auto bytes = Editor::project.files().read(it->path());
                if (!bytes) return fail(bytes.error());
                if (auto result = index(name, *bytes); !result) return result;
            }
        }
        if (ec) return fail("Cannot list Origins: " + ec.message());
        return {};
    }
    Status propagate(const std::string& name, Revision& revision, Selection& next, int skip) {
        if (auto status = Asset::validate(revision.after, validator(doc_.catalog)); !status) return status;
        OriginMerge merge(revision.before, revision.after);
        if (auto status = merge.prepare(); !status) return status;
        auto apply = [&](Scene& target, int selected) -> Status {
            if (std::ranges::none_of(target.objects, [&](const auto& obj) {
                    return obj.origin == name && obj.originPath.empty() && obj.id != selected;
                })) return {};
            const auto baseline = target;
            return merge.apply(target, baseline, name, selected);
        };
        for (auto& scene : next.data.scenes)
            if (auto status = apply(scene, &scene == &next.scene() ? skip : 0); !status) return status;
        for (const auto& parent : parents_[name]) {
            auto entry = updates_.find(parent);
            if (entry == updates_.end()) {
                auto scene = read(parent);
                if (!scene) return fail(scene.error());
                entry = updates_.emplace(parent, Revision{*scene, std::move(*scene)}).first;
            }
            if (auto status = apply(entry->second.after, 0); !status) return status;
        }
        auto bytes = serialize(revision.after, "json");
        if (!bytes) return fail(bytes.error());
        next.origins[name] = std::move(*bytes);
        return {};
    }
public:
    explicit OriginLibrary(Document& doc) : doc_(doc) {}
    static void ensureCamera(Scene& scene) {
        if (std::ranges::any_of(scene.objects, &Object::spatial)) SceneEdits::ensureCamera(scene);
    }
    Status verify(const std::string& name, const Scene& scene) {
        auto order = Asset::order(name, [&](const std::string& key) -> Result<Names> {
            if (key == name) return Asset::dependencies(scene);
            auto child = read(key);
            if (!child) return fail(child.error());
            return Asset::dependencies(*child);
        });
        return order ? Status{} : Status(fail(order.error()));
    }
    Result<Scene> load(const std::string& name) {
        auto scene = read(name);
        if (!scene) return scene;
        if (auto status = verify(name, *scene); !status) return fail(status.error());
        return scene;
    }
    Status publish(const std::string& name, const Scene& previous, const Scene& source, Selection next, int skip) {
        if (auto status = verify(name, source); !status) return status;
        if (auto status = discover(name); !status) return status;
        auto order = Asset::order(name, [&](const auto& key) -> Result<Names> { return parents_[key]; });
        if (!order) return fail(order.error());
        const int selected = next.object() ? next.object()->id : 0;
        updates_.emplace(name, Revision{previous, source});
        for (const auto& key : std::views::reverse(*order))
            if (auto status = propagate(key, updates_.at(key), next, key == name ? skip : 0); !status)
                return status;
        for (auto& scene : next.data.scenes) ensureCamera(scene);
        next.index = next.scene().indexOf(selected);
        if (auto status = next.data.validate(validator(doc_.catalog)); !status) return status;
        doc_.applyOrigin(std::move(next));
        return {};
    }
};
}
