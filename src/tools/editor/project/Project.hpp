#pragma once

#include "PlayModules.hpp"
#include "UndoTree.hpp"
#include <Alpha/Engine/Authoring/SceneFiles.hpp>
#include <Alpha/Engine/Authoring/PlaySession.hpp>
#include <Alpha/Engine/Authoring/SpriteSlicer.hpp>
#include <Alpha/Engine/SaveFile.hpp>
#include <Alpha/Engine/FrameClock.hpp>
#include <algorithm>
#include <charconv>
#include <filesystem>
#include <optional>
#include <random>
#include <unordered_map>

namespace Editor {
using namespace Alpha::Engine;

using Authoring::LevelFormat;
using Object = Authoring::SceneObject<LevelFormat>;
using Links = Authoring::SceneLinks<LevelFormat>;
using Scene = Authoring::Scene<LevelFormat>;
using Project = Authoring::SceneProject<LevelFormat>;
using Authoring::materialPath;
using Authoring::modelPath;
using Authoring::originName;
using Authoring::SceneFiles;
using Alpha::Engine::Levels::SpriteClip;
using Alpha::Engine::Levels::SpriteCell;
using Alpha::Engine::Levels::SpriteSettings;
using SpriteData = Authoring::SpriteData<SpriteClip>;
using SpriteFrames = SpriteData::SpriteFrames;
using SpriteLibrary = Authoring::SpriteLibrary<SpriteClip>;
using SpriteSlicer = Authoring::SpriteSlicer<SpriteData>;

inline auto validator(const PlayApi* api) { return api ? api->validate : nullptr; }

struct Selection {
    Project data{{{"Untitled", {}}}};
    int page{}, index{-1};
    std::map<std::string, std::string> origins{};
    Scene& scene() { return data.scenes[page]; }
    Object* object() {
        return index >= 0 && unsigned(index) < scene().objects.size() ? &scene().objects[index] : nullptr;
    }
};

class Document {
    std::filesystem::path path_;
    std::optional<std::filesystem::file_time_type> stamp_;
    UndoTree<Selection, 64> history_;
    SceneFiles files_;
    struct Version {
        std::string initial, saved;
    };
    std::map<std::string, Version> versions_;
    Status saveOrigins() {
        std::vector<std::pair<std::string, const std::string*>> pending;
        for (auto& [name, v] : versions_) {
            auto staged = edit.origins.find(name);
            const auto& next = staged == edit.origins.end() ? v.initial : staged->second;
            if (v.saved == next)
                continue;
            auto file = originFile(name);
            std::error_code ec;
            if (std::filesystem::canonical(file, ec) != file || ec)
                return fail("Invalid Origin path " + name);
            auto disk = readDocumentFile(file);
            if (!disk || *disk != v.saved)
                return fail("Origin changed on disk: " + name);
            pending.emplace_back(name, &next);
        }
        for (auto& [name, bytes] : pending) {
            if (auto result = writeDocumentFile(originFile(name), *bytes); !result)
                return result;
            versions_.at(name).saved = *bytes;
        }
        return {};
    }
    Status syncStamp() {
        std::error_code ec;
        auto stamp = std::filesystem::last_write_time(path_, ec);
        if (ec)
            return fail(ec.message());
        stamp_ = stamp;
        return {};
    }

  public:
    const PlayApi* catalog{};
    Selection edit;
    bool dirty{};
    explicit Document(std::filesystem::path path) : path_(std::move(path)) {}
    const std::filesystem::path& path() const { return path_; }
    std::filesystem::path originFile(const std::string& name) const {
        return path_.parent_path() / "origins" / name;
    }
    Result<std::string> origin(const std::string& name) {
        if (!originName(name))
            return fail("Invalid Origin name");
        auto file = originFile(name);
        std::error_code ec;
        if (std::filesystem::canonical(file, ec) != file || ec)
            return fail("Missing or invalid Origin: " + name);
        auto bytes = readDocumentFile(file);
        if (!bytes)
            return fail(bytes.error());
        auto& version = versions_.try_emplace(name, *bytes, *bytes).first->second;
        if (version.saved != *bytes)
            return fail("Origin changed on disk. Reopen the project before applying.");
        if (auto it = edit.origins.find(name); it != edit.origins.end())
            return it->second;
        return version.initial;
    }
    const auto& history() const { return history_; }
    void store(std::string label = "Edit scene") {
        history_.current() = edit;
        history_.append(std::move(label));
        dirty = true;
    }
    void checkout(unsigned id) {
        if (!history_.contains(id) || id == history_.head())
            return;
        history_.current() = std::move(edit);
        history_.visit(id, [](auto&, bool) {});
        edit = std::move(history_.current());
        dirty = history_.saved() != history_.head();
    }
    void undo(bool redo = false) { checkout(history_.target(redo)); }
    Status load() {
        std::error_code ec;
        if (!std::filesystem::exists(path_, ec) && !ec && !stamp_)
            return {};
        SceneFiles files;
        auto file = files.load<Project>(path_,validator(catalog));
        if (!file) return fail(file.error());
        const bool existing = stamp_.has_value() || dirty;
        if (auto result = syncStamp(); !result)
            return result;
        if (existing)
            store("Reload scenes");
        else
            history_.reset();
        files_ = std::move(files);
        edit = {std::move(*file)};
        for (const auto& [name, version] : versions_)
            if (version.initial != version.saved)
                edit.origins.emplace(name, version.saved);
        history_.markSaved();
        dirty = false;
        return {};
    }
    Status save() {
        if (auto result = edit.data.validate(validator(catalog)); !result)
            return result;
        std::error_code ec;
        const auto exists = std::filesystem::exists(path_, ec);
        if (ec || exists != stamp_.has_value() ||
            (exists && (std::filesystem::last_write_time(path_, ec) != *stamp_ || ec)))
            return fail("File changed on disk. Reload before saving.");
        if (auto result = saveOrigins(); !result)
            return result;
        if (auto result = files_.save(path_, edit.data); !result)
            return result;
        if (auto result = syncStamp(); !result)
            return result;
        history_.markSaved();
        dirty = false;
        return {};
    }
};

using PlaySession = Authoring::PlaySession<LevelFormat, PlayModules>;
}
