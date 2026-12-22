#pragma once

#include <Alpha/Engine/SaveFile.hpp>
#include <filesystem>
#include <map>
#include <set>
#include <vector>

namespace Editor {
class SceneFiles {
    struct File {
        std::string path, disk, normalized;
    };
    std::map<std::string, File, std::less<>> saved_;
    std::vector<std::string> order_;

    static std::string key(std::string path) {
        for (auto& c : path)
            if (c >= 'A' && c <= 'Z')
                c = char(c - 'A' + 'a');
        return path;
    }

    static bool valid(const std::string& path) {
        return path.starts_with("scenes/") && path.ends_with(".json") && path.size() > 12 &&
               path.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-. ",
                                      7) == std::string::npos &&
               !path.contains("..");
    }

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
    Alpha::Engine::Status resolve(const std::filesystem::path& root, Alpha::Json::Array& scenes) {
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
            auto bytes = readDocumentFile(root / *ref);
            if (!bytes)
                return fail(bytes.error());
            auto scene = decodeDocument(*bytes, "json");
            if (!scene)
                return fail(*ref + ": " + scene.error());
            auto* name = scene->find("name");
            if (!name || !name->getIf<std::string>())
                return fail("Missing scene name: " + *ref);
            order_.push_back(*ref);
            if (!saved_.emplace(*name->getIf<std::string>(), File{*ref, std::move(*bytes), {}}).second)
                return fail("Duplicate scene name");
            item = std::move(*scene);
        }
        return {};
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
                auto current = readDocumentFile(root / file.path);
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
        for (auto& [name, file] : changes) {
            if (auto result = writeDocumentFile(root / file.path, file.disk); !result)
                return result;
            saved_[name] = std::move(file);
        }
        if (refs != order_) {
            Alpha::Json::Array list(refs.begin(), refs.end());
            auto json = Alpha::Json::Codec{}.serialize(Alpha::Json::Object{{"scenes", std::move(list)}});
            if (!json)
                return fail(json.error());
            if (auto result = writeDocumentFile(path, pretty(*json)); !result)
                return result;
            order_ = std::move(refs);
            std::erase_if(saved_, [&](const auto& entry) { return !paths.contains(key(entry.second.path)); });
        }
        return {};
    }
};
}
