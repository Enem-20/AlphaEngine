#pragma once

#include "ProjectFileIndex.hpp"
#include <map>
#include <span>

namespace Editor {
// The destructive-operation guard and the read-only audit must interpret
// paths, palette aliases and implicit sidecar references identically.
class AssetReferenceTokens {
    using Path = std::filesystem::path;
    std::map<std::string, std::string, std::less<>> palettes_;
    Path folder_;

    static bool json(const Alpha::Json::Value& value, auto& reference) {
        if (auto* key = value.getIf<std::string>()) return reference(*key);
        if (auto* fields = value.getIf<Alpha::Json::Object>())
            for (const auto& [name, item] : *fields)
                if (json(item, reference)) return true;
        if (auto* list = value.getIf<Alpha::Json::Array>())
            for (const auto& item : *list)
                if (json(item, reference)) return true;
        return false;
    }

public:
    static std::string utf8(const Path& path) {
        const auto bytes = path.generic_u8string();
        return {bytes.begin(), bytes.end()};
    }

    static bool source(const Path& path) {
        const auto ext = utf8(path.extension());
        return ext == ".json" || ext == ".mat" || ext == ".lua" || ext == ".fnt" || ext == ".obj" ||
               ext == ".mtl" || ext == ".cpp" || ext == ".hpp" || ext == ".h" || ext == ".cmake" ||
               ext == ".slang" || ext == ".slangh" || ext == ".shade" || ext == ".avariant" ||
               path.filename() == "CMakeLists.txt";
    }

    void indexPalettes(const std::string& path, const std::string& text) {
        auto doc = Alpha::Engine::decodeDocument(text, "json");
        if (!doc) return;
        const auto* name = doc->find("name");
        const auto* palettes = doc->find("palettes");
        if (!name || !name->getIf<std::string>() || !palettes || !palettes->getIf<Alpha::Json::Object>()) return;
        for (const auto& [id, fields] : *palettes->getIf<Alpha::Json::Object>())
            palettes_.emplace(*name->getIf<std::string>() + "_" + id, path);
    }

    bool candidates(std::string_view value, auto&& matches) const {
        if (auto it = palettes_.find(value); it != palettes_.end()) return matches(it->second);
        if (value.empty() || value.find_first_of("./") == value.npos || value.contains('\0')) return false;
        if (value.starts_with("UI/")) return matches("src/ui/" + std::string(value.substr(3)));
        if (value.starts_with("Lua/")) return matches("src/scripts/lua/" + std::string(value.substr(4)));
        if (value.ends_with(".origin.json") &&
            matches("assets/origins/" + std::string(value))) return true;
        const auto key = Path(std::u8string(value.begin(), value.end())).lexically_normal();
        if (key.is_absolute()) return false;
        if (matches(utf8(key)) || matches(utf8("assets" / key)) ||
            (!folder_.empty() && matches(utf8((folder_ / key).lexically_normal())))) return true;
        if (value.ends_with(".lua") && matches(utf8("src/scripts/lua" / key))) return true;
        if (value.starts_with("shaders/")) {
            auto shader = "assets" / key;
            if (shader.extension() == ".slang" || shader.extension() == ".shade" ||
                shader.extension() == ".avariant" || shader.extension() == ".ashader")
                shader.replace_extension();
            for (auto suffix : {".slang", ".shade", ".avariant", ".ashader"})
                if (matches(utf8(shader) + suffix)) return true;
        }
        return false;
    }

    bool scan(const std::string& source, const std::string& text, auto&& reference, auto&& matches) {
        folder_ = Path(std::u8string(source.begin(), source.end())).parent_path();
        if (source.starts_with("assets/materials/sprites/")) {
            if (source.ends_with(".mat") && matches(source.substr(0, source.size() - 4) + ".sprite.json")) return true;
            if (source.ends_with(".sprite.json") && matches(source.substr(0, source.size() - 12) + ".mat")) return true;
        }
        if (source.ends_with(".json") || source.ends_with(".mat")) {
            auto document = Alpha::Engine::decodeDocument(text, "json");
            if (document) return json(*document, reference);
        }
        std::string_view rest = text;
        while (!rest.empty()) {
            auto line = rest.substr(0, rest.find('\n'));
            rest.remove_prefix(std::min(rest.size(), line.size() + 1));
            if (line.starts_with("mtllib ") || line.starts_with("map_")) {
                if (auto space = line.find(' '); space != line.npos && reference(line.substr(space + 1))) return true;
            }
            for (auto pos = line.find_first_of("\"'"); pos != line.npos; pos = line.find_first_of("\"'")) {
                const auto quote = line[pos];
                line.remove_prefix(pos + 1);
                auto end = line.find(quote);
                if (end == line.npos) continue;
                if (reference(line.substr(0, end))) return true;
                line.remove_prefix(end + 1);
            }
        }
        return false;
    }
};

class AssetReferences {
    using Path = std::filesystem::path;
    using Status = Alpha::Engine::Status;
    using Drafts = std::map<Path, std::string>;
    std::vector<std::string> targets_;
    std::string owner_, error_;
    AssetReferenceTokens tokens_;

    bool selected(std::string_view path) const {
        return std::ranges::any_of(targets_, [&](const auto& key) {
            return path.starts_with(key) && (path.size() == key.size() || path[key.size()] == '/');
        });
    }
    bool matches(std::string_view path) {
        if (path == owner_ || !selected(path)) return false;
        error_ = owner_ + " references " + std::string(path);
        return true;
    }
    bool reference(std::string_view value) {
        return tokens_.candidates(value, [&](std::string_view path) { return matches(path); });
    }
    bool scan(const std::string& source, const std::string& text) {
        owner_ = source;
        return tokens_.scan(source, text, [&](std::string_view value) { return reference(value); },
                             [&](std::string_view path) { return matches(path); });
    }

public:
    Status check(const Path& root, std::span<const Path> paths, const auto& edit, const Drafts& drafts) {
        using namespace Alpha::Engine;
        targets_.clear();
        tokens_ = {};
        for (const auto& path : paths) {
            auto key = AssetReferenceTokens::utf8(path.lexically_relative(root));
            if (key == "assets" || key.starts_with("assets/") || key == "src" || key == "src/ui" ||
                key.starts_with("src/ui/") || key == "src/ui.lua" || key == "src/scripts" || key.starts_with("src/scripts/"))
                targets_.push_back(std::move(key));
        }
        if (targets_.empty()) return {};
        ProjectFileIndex index;
        index.projectSourcesOnly();
        if (auto status = index.update(root, {}); !status) return status;
        index.each([&](const ProjectFileIndex::Entry& entry) {
            if (entry.label.starts_with("assets/ui/styles/") && entry.label.ends_with(".style.json") && selected(entry.label))
                if (auto text = readDocumentFile(entry.path)) tokens_.indexPalettes(entry.label, *text);
            return true;
        });
        for (const auto& scene : edit.data.scenes) {
            owner_ = "scene " + scene.name;
            for (const auto& object : scene.objects) {
                if (reference(object.material) || reference(object.model) || reference(object.origin)) return fail(error_);
                for (const auto& component : object.components) {
                    if (reference(component.type) || reference(component.material)) return fail(error_);
                    for (const auto& field : component.fields)
                        if (field.text && reference(*field.text)) return fail(error_);
                }
            }
        }
        for (const auto& [name, text] : edit.origins)
            if (scan("assets/origins/" + name, text)) return fail(error_);
        for (const auto& [path, text] : drafts)
            if (scan(AssetReferenceTokens::utf8(path.lexically_relative(root)), text)) return fail(error_);
        Status result;
        index.each([&](const ProjectFileIndex::Entry& entry) {
            if (!AssetReferenceTokens::source(entry.path)) return true;
            auto text = readDocumentFile(entry.path);
            if (!text) result = fail("Cannot check references in " + entry.label);
            else if (scan(entry.label, *text)) result = fail(error_);
            return bool(result);
        });
        return result;
    }
};
}
