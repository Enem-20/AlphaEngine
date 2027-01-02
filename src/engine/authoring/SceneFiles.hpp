#pragma once

#include "SceneComposition.hpp"

#include <Alpha/Engine/SaveFile.hpp>
#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <span>
#include <vector>

namespace Alpha::Engine::Authoring {
class SceneFiles {
    struct File {
        std::string path, disk, normalized;
    };
    std::map<std::string, File, std::less<>> saved_;
    std::vector<std::string> order_;
    std::string index_;

    static std::string key(std::string path) {
        for (auto& c : path)
            if (c >= 'A' && c <= 'Z')
                c = char(c - 'A' + 'a');
        return path;
    }

  public:
    static bool valid(const std::string& path) {
        return path.starts_with("scenes/") && path.ends_with(".json") && path.size() > 12 &&
               !path.ends_with("/.json") && !path.contains("//") && !path.contains("/./") &&
               path.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-. /",
                                      7) == std::string::npos &&
               !path.contains("..");
    }

  private:
    static std::string pretty(std::string_view json) {
        std::string out;
        int depth = 0;
        bool quoted = false, escaped = false;
        auto line = [&] {
            out += '\n';
            out.append(depth * 2, ' ');
        };
        char last{};
        for (char c : json) {
            if (quoted) {
                if (!escaped && c == '"')
                    quoted = false;
                escaped = !escaped && c == '\\';
            } else {
                if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                    continue;
                if (c == '}' || c == ']') {
                    --depth;
                    if (last != '[' && last != '{')
                        line();
                } else if (last == '[' || last == '{' || last == ',')
                    line();
                if (c == '{' || c == '[')
                    ++depth;
                if (c == '"')
                    quoted = true;
                if (last == ':')
                    out += ' ';
            }
            out += c;
            last = c;
        }
        return out + '\n';
    }

  public:
    // Use the same source for loading and for detecting changes before a
    // custom commit, e.g. an editor that keeps drafts outside the workspace.
    using Reader = Result<std::string> (*)(const std::filesystem::path&);

    // Source scenes and generated scene additions use the same component
    // representation. Only legacy source files may omit an object ID.
    static Status normalizeObject(Alpha::Json::Value& item, int ordinal = 0) {
        auto* fields = item.getIf<Alpha::Json::Object>();
        if (!fields) return fail("Expected a scene object");
        if (ordinal) fields->try_emplace("id", ordinal);
        fields->try_emplace("parent", 0);
        fields->try_emplace("components", Alpha::Json::Array{});
        fields->try_emplace("origin", "");
        fields->try_emplace("originNode", 0);
        fields->try_emplace("originOverrides", Alpha::Json::Array{});
        fields->try_emplace("originPath", Alpha::Json::Array{});
        if (auto* entries = fields->at("components").getIf<Alpha::Json::Array>())
            for (auto& component : *entries)
                if (auto* value = component.getIf<Alpha::Json::Object>())
                    value->try_emplace("material", "");
        return SceneSchema::upgrade(*fields);
    }

    struct Write {
        std::filesystem::path path;
        const std::string* before;
        const std::string& after;
    };

    std::string_view sourcePath(const std::string& name) const {
        const auto file = saved_.find(name);
        return file == saved_.end() ? std::string_view{} : std::string_view(file->second.path);
    }
    bool references(std::string_view path) const {
        return std::ranges::any_of(order_, [&](std::string_view ref) {
            return ref.starts_with(path) && (ref.size() == path.size() || ref[path.size()] == '/');
        });
    }
    void visitSources(auto&& index, auto&& scene) {
        index(index_, order_);
        for (auto& [name, file] : saved_) scene(file.path, file.disk, file.normalized);
    }

    template<class Project>
    Result<Project> load(const std::filesystem::path& path, auto check, Reader read = readDocumentFile) {
        auto file = decodeProject<Project>(path, check, read, this);
        if (!file) return file;
        // Serialize the edit baseline after releasing the decoded JSON tree.
        if (auto result = remember(*file); !result) return fail(result.error());
        return file;
    }

    // Players need the validated scene data but never save edits back to disk.
    template<class Project>
    static Result<Project> loadSnapshot(const std::filesystem::path& path, auto check, Reader read = readDocumentFile) {
        return decodeProject<Project>(path, check, read, nullptr);
    }

  private:
    template<class Project>
    static Result<Project> decodeProject(const std::filesystem::path& path, auto check, Reader read, SceneFiles* edits) {
        auto bytes = read(path);
        if (!bytes)
            return fail(bytes.error());
        auto json = decodeDocument(*bytes, "json");
        if (!json)
            return fail(json.error());
        auto array = [](Alpha::Json::Value& value, const char* key) -> Alpha::Json::Array* {
            auto* fields = value.getIf<Alpha::Json::Object>();
            if (!fields || !fields->contains(key))
                return nullptr;
            return fields->at(key).getIf<Alpha::Json::Array>();
        };
        Alpha::Json::Array* scenes = array(*json, "scenes");
        if (!scenes)
            return fail("Expected scenes");
        if (auto result = resolveSources(path.parent_path(), *scenes, read, edits); !result)
            return fail(result.error());
        for (auto& scene : *scenes) {
            Alpha::Json::Array* objects = array(scene, "objects");
            if (!objects)
                return fail("Expected objects");
            auto& settings = *scene.getIf<Alpha::Json::Object>();
            settings.try_emplace("unitAlias", "");
            settings.try_emplace("unitScale", 1.0);
            settings.try_emplace("canvasWidth", 320);
            settings.try_emplace("canvasHeight", 240);
            int ordinal = 0;
            for (auto& item : *objects)
                if (auto status = normalizeObject(item, ++ordinal); !status) return fail(status.error());
        }
        auto file = fromValue<Project>(*json);
        if (!file)
            return fail(file.error());
        if (auto result = file->validate(check); !result)
            return fail(result.error());
        if (edits) edits->index_ = std::move(*bytes);
        return file;
    }
    static Status resolveSources(const std::filesystem::path& root, Alpha::Json::Array& scenes,
                                 Reader read, SceneFiles* edits) {
        using namespace Alpha::Engine;
        std::set<std::string> paths;
        for (auto& item : scenes) {
            auto* ref = item.getIf<std::string>();
            if (!ref)
                return fail("Expected a scene file path");
            std::error_code ec;
            if (!valid(*ref) || !paths.insert(key(*ref)).second ||
                std::filesystem::canonical(root / *ref, ec) !=
                    std::filesystem::absolute(root / *ref).lexically_normal() ||
                ec)
                return fail("Invalid scene reference: " + *ref);
            auto bytes = read(root / *ref);
            if (!bytes)
                return fail(bytes.error());
            auto scene = decodeDocument(*bytes, "json");
            if (!scene)
                return fail(*ref + ": " + scene.error());
            auto* name = scene->find("name");
            if (!name || !name->getIf<std::string>())
                return fail("Missing scene name: " + *ref);
            // SceneProject::validate also checks names for a read-only snapshot.
            if (edits) {
                edits->order_.push_back(*ref);
                if (!edits->saved_.emplace(*name->getIf<std::string>(), File{*ref, std::move(*bytes), {}}).second)
                    return fail("Duplicate scene name");
            }
            item = std::move(*scene);
        }
        return {};
    }
  public:
    Status resolve(const std::filesystem::path& root, Alpha::Json::Array& scenes, Reader read = readDocumentFile) {
        return resolveSources(root, scenes, read, this);
    }
    Alpha::Engine::Status remember(const auto& project) {
        for (const auto& scene : project.scenes) {
            auto json = Alpha::Engine::serialize(scene, "json");
            if (!json)
                return Alpha::Engine::fail(json.error());
            saved_.at(scene.name).normalized = std::move(*json);
        }
        return {};
    }
    Alpha::Engine::Status save(const std::filesystem::path& path, const auto& project) {
        return save(path, project, [](std::span<const Write> writes) -> Status {
            for (const auto& item : writes) {
                auto status = item.before ? writeDocumentFile(item.path, item.after)
                                          : createDocumentFile(item.path, item.after);
                if (!status) return status;
            }
            return {};
        });
    }
    Alpha::Engine::Status save(const std::filesystem::path& path, const auto& project, auto&& commit,
                               Reader read = readDocumentFile) {
        using namespace Alpha::Engine;
        std::vector<std::string> refs;
        std::map<std::string, File> changes;
        const auto root = std::filesystem::absolute(path).parent_path().lexically_normal();
        std::error_code error;
        std::filesystem::create_directories(root / "scenes", error);
        if (error || std::filesystem::canonical(root / "scenes", error) != root / "scenes" || error)
            return fail("Invalid scene directory");
        for (const auto& scene : project.scenes) {
            auto found = saved_.find(scene.name);
            auto json = serialize(scene, "json");
            if (!json)
                return fail(json.error());
            File file;
            if (found != saved_.end()) {
                file.path = found->second.path;
                refs.push_back(file.path);
                if (found->second.normalized == *json)
                    continue;
                if (std::filesystem::canonical(root / file.path, error) != root / file.path || error)
                    return fail("Invalid scene path: " + file.path);
                auto current = read(root / file.path);
                if (!current || *current != found->second.disk)
                    return fail("Scene changed on disk: " + file.path);
            } else {
                std::string id;
                for (unsigned char c : scene.name) {
                    constexpr char digits[] = "0123456789abcdef";
                    id += digits[c >> 4];
                    id += digits[c & 15];
                }
                file.path = "scenes/" + scene.name + ".json";
                if (!valid(file.path))
                    file.path = "scenes/scene-" + id + ".json";
                std::error_code ec;
                const auto stem = file.path.substr(0, file.path.size() - 5);
                for (int suffix = 2; std::filesystem::exists(root / file.path, ec) && !ec; ++suffix)
                    file.path = stem + "-" + std::to_string(suffix) + ".json";
                if (ec)
                    return fail(ec.message());
                refs.push_back(file.path);
            }
            file.normalized = std::move(*json);
            file.disk = pretty(file.normalized);
            changes.emplace(scene.name, std::move(file));
        }
        std::set<std::string> paths;
        for (const auto& ref : refs)
            if (!paths.insert(key(ref)).second)
                return fail("Duplicate scene path: " + ref);
        std::vector<Write> writes;
        for (const auto& [name, file] : changes) {
            auto prior = saved_.find(name);
            writes.push_back({root / file.path, prior == saved_.end() ? nullptr : &prior->second.disk, file.disk});
        }
        std::string nextIndex;
        if (refs != order_) {
            Alpha::Json::Array list(refs.begin(), refs.end());
            auto json = Alpha::Json::Codec{}.serialize(Alpha::Json::Object{{"scenes", std::move(list)}});
            if (!json)
                return fail(json.error());
            nextIndex = pretty(*json);
            writes.push_back({root / path.filename(), index_.empty() ? nullptr : &index_, nextIndex});
        }
        if (auto result = commit(std::span<const Write>(writes)); !result) return result;
        for (auto& [name, file] : changes) saved_[name] = std::move(file);
        if (refs != order_) {
            index_ = std::move(nextIndex);
            order_ = std::move(refs);
            std::erase_if(saved_, [&](const auto& entry) { return !paths.contains(key(entry.second.path)); });
        }
        return {};
    }
};
}
