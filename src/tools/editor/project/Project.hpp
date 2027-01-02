#pragma once
#include "EditorProject.hpp"

#include "PlayModules.hpp"
#include "NetworkAuthoring.hpp"
#include "ProjectChanges.hpp"
#include "SceneHistory.hpp"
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
    std::vector<int> selectedIds;
    int anchorId{};
    std::map<std::string, std::string> origins{};
    Scene& scene() { return data.scenes[page]; }
    Object* object() {
        return index >= 0 && unsigned(index) < scene().objects.size() ? &scene().objects[index] : nullptr;
    }
    std::vector<int> selection() const {
        std::vector<int> result;
        const auto& objects = data.scenes[page].objects;
        if (selectedIds.size() <= 4) {
            for (int id : selectedIds) {
                const int found = unsigned(index) < objects.size() && id && objects[index].id == id
                    ? index : data.scenes[page].indexOf(id);
                if (found >= 0 && !std::ranges::contains(result, found)) result.push_back(found);
            }
        } else {
            std::unordered_map<int, size_t> slots;
            slots.reserve(selectedIds.size());
            for (int id : selectedIds)
                if (id) slots.try_emplace(id, slots.size());
            result.resize(slots.size(), -1);
            for (int i = 0; i < int(objects.size()); ++i) {
                auto it = slots.find(objects[i].id);
                if (it != slots.end() && result[it->second] < 0) result[it->second] = i;
            }
            std::erase(result, -1);
        }
        if (result.empty() && index >= 0 && unsigned(index) < objects.size())
            result.push_back(index);
        return result;
    }
    bool selected(int objectIndex) const {
        const auto indices = selection();
        return std::ranges::find(indices, objectIndex) != indices.end();
    }
    struct Change {
        std::vector<int> indices;
        int active, anchor;
    };
    Change pick(int item, bool control, bool shift, const std::vector<int>& order) const {
        const int previous = anchorId ? data.scenes[page].indexOf(anchorId) : index;
        const int anchor = previous < 0 ? item : previous;
        auto current = selection();
        if (shift) {
            auto first = std::ranges::find(order, anchor);
            auto last = std::ranges::find(order, item);
            std::vector<int> range;
            if (first == order.end() || last == order.end()) range.push_back(item);
            else {
                if (first > last) std::swap(first, last);
                range.assign(first, last + 1);
            }
            if (control) range.insert(range.end(), current.begin(), current.end());
            return {std::move(range), item, anchor};
        }
        auto found = std::ranges::find(current, item);
        if (control) {
            if (found == current.end()) current.push_back(item);
            else current.erase(found);
            return {std::move(current), item, item};
        }
        if (found != current.end()) return {std::move(current), item, anchor};
        return {{item}, item, item};
    }
    void select(std::vector<int> indices, int active, int anchor = -1) {
        const auto& objects = scene().objects;
        selectedIds.clear();
        std::vector<bool> seen;
        if (indices.size() > 1) seen.resize(objects.size());
        int last = -1;
        bool hasActive = false;
        for (int i : indices) {
            if (unsigned(i) >= objects.size() || (!seen.empty() && seen[i])) continue;
            if (!seen.empty()) seen[i] = true;
            selectedIds.push_back(objects[i].id);
            hasActive |= i == active;
            last = i;
        }
        index = hasActive ? active : last;
        if (anchor < 0 || unsigned(anchor) >= objects.size())
            anchor = index;
        anchorId = anchor < 0 ? 0 : objects[anchor].id;
    }
};

class Document {
    std::filesystem::path path_;
    std::optional<std::filesystem::file_time_type> stamp_;
    bool draft_{};
    SceneHistory<Selection, Object> history_;
    std::uint64_t revision_{};
    // Only keep IDs requested by the inspector. Store indices, never pointers
    // or labels, so renaming an object is visible immediately.
    struct ObjectLookup {
        static constexpr std::size_t capacity = 128; // Bound transient and missing IDs during Play.
        std::unordered_map<int, int> indices;
        std::uint64_t revision{};
        std::size_t count{};
        int page{-1};
    } lookup_;
    SceneFiles files_;
    struct Version {
        std::string initial, saved;
    };
    std::map<std::string, Version> versions_;
    Status verifySources() {
        std::error_code ec;
        const bool exists = std::filesystem::exists(path_, ec);
        if (ec || exists != stamp_.has_value()) return fail("File changed on disk. Reload before saving.");
        if (!exists) return {};
        if (!Editor::project.files().active()) {
            if (std::filesystem::last_write_time(path_, ec) != *stamp_ || ec)
                return fail("File changed on disk. Reload before saving.");
            return {};
        }
        // Applying a draft on checkout updates the index timestamp while
        // leaving its contents as seen by this document unchanged.
        // SceneFiles only writes changed scenes. Refuse a partial save after
        // external deletion of an untouched file in the open project.
        const auto root = std::filesystem::absolute(path_).parent_path().lexically_normal();
        Status result{};
        files_.visitSources([&](const auto& index, const auto& order) {
            if (!ProjectChanges::inside(root, root / path_.filename())) {
                result = fail("Scene index missing or invalid. Reload before saving.");
                return;
            }
            auto current = Editor::project.files().read(path_);
            if (!current || *current != index) {
                result = fail("Scene index changed on disk. Reload before saving.");
                return;
            }
            for (const auto& ref : order) {
                if (!ProjectChanges::inside(root, root / ref)) {
                    result = fail("Scene file missing or moved. Reload before saving: " + ref);
                    return;
                }
            }
        }, [](const auto&...) {});
        return result;
    }
    Status commitFiles(std::span<const SceneFiles::Write> scenes, ProjectChanges::Progress progress, void* context) {
        std::vector<ProjectChange> changes;
        changes.reserve(versions_.size() + scenes.size());
        for (auto& [name, v] : versions_) {
            auto staged = edit.origins.find(name);
            const auto& next = staged == edit.origins.end() ? v.initial : staged->second;
            if (v.saved == next)
                continue;
            changes.push_back({originFile(name), v.saved, next});
        }
        const auto origins = changes.size();
        for (const auto& file : scenes) {
            auto& change = changes.emplace_back();
            change.path = file.path;
            if (file.before) change.before = *file.before;
            else change.kind = ProjectChange::Kind::Create;
            change.after = file.after;
        }
        auto root = std::filesystem::absolute(path_).parent_path().lexically_normal();
        if (auto result = ProjectChanges::commit(root, changes, ProjectChangeDirection::Replace, {}, progress, context);
            !result) return result;
        for (auto& change : std::span(changes).first(origins))
            versions_.at(change.path.lexically_relative(root / "origins").generic_string()).saved = std::move(change.after);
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
    explicit Document(std::filesystem::path path, bool draft = false) : path_(std::move(path)), draft_(draft) {}
    const std::filesystem::path& path() const { return path_; }
    std::filesystem::path sceneFile() const {
        if (edit.page < 0 || std::size_t(edit.page) >= edit.data.scenes.size()) return {};
        auto ref = files_.sourcePath(edit.data.scenes[edit.page].name);
        return ref.empty() ? std::filesystem::path{} : path_.parent_path() / ref;
    }
    bool usesFile(const std::filesystem::path& entry) const {
        if (path_.empty()) return false;
        const auto index = path_.lexically_relative(entry);
        if (!index.empty() && *index.begin() != "..") return true;
        const auto relative = entry.lexically_relative(path_.parent_path());
        if (relative.empty()) return false;
        if (*relative.begin() == "scenes") return files_.references(relative.generic_string());
        if (*relative.begin() != "origins") return false;
        return std::ranges::any_of(versions_, [&](const auto& version) {
            auto file = originFile(version.first).lexically_relative(entry);
            return !file.empty() && *file.begin() != "..";
        });
    }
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
        auto bytes = Editor::project.files().read(file);
        if (!bytes)
            return fail(bytes.error());
        Editor::project.files().preview(file);
        auto& version = versions_.try_emplace(name, *bytes, *bytes).first->second;
        if (version.saved != *bytes)
            return fail("Origin changed on disk. Reopen the project before applying.");
        if (auto it = edit.origins.find(name); it != edit.origins.end())
            return it->second;
        return version.initial;
    }
    const auto& history() const { return history_.tree(); }
    void visitAssets(auto& visitor) {
        visitor.state(edit);
        history_.visitAssets(visitor);
        visitor.origins(versions_);
        files_.visitSources([&](auto& index, auto& order) {
            visitor.savedSource("assets/scenes.json", index);
            for (auto& ref : order) visitor.reference(ref);
        }, [&](auto& path, auto& disk, auto& normalized) {
            const auto file = "assets/" + path;
            visitor.savedSource(file, disk);
            visitor.source(file, normalized);
            visitor.reference(path);
        });
    }
    void assetsRelocated(bool indexChanged) {
        ++revision_;
        if (indexChanged) (void)syncStamp();
    }
    std::uint64_t revision() const { return revision_; }
    int objectIndex(int id) {
        if (id <= 0) return -1;
        const auto& scene = edit.scene();
        auto& cache = lookup_;
        if (cache.revision != revision_ || cache.page != edit.page || cache.count != scene.objects.size() ||
            cache.indices.size() > ObjectLookup::capacity) {
            cache.indices.clear();
            cache.revision = revision_;
            cache.page = edit.page;
            cache.count = scene.objects.size();
        }
        auto [slot, inserted] = cache.indices.try_emplace(id, -1);
        int& index = slot->second;
        if (inserted || (index >= 0 && scene.objects[index].id != id)) index = scene.indexOf(id);
        return index;
    }
    void store(std::string label = "Edit scene") {
        ++revision_;
        if (draft_) history_.reset();
        else history_.store(edit, std::move(label));
        dirty = true;
    }
    void applyOrigin(Selection next) {
        ++revision_;
        history_.origin(edit, std::move(next));
        dirty = true;
    }
    void checkout(unsigned id) {
        if (!history_.checkout(edit, id)) return;
        ++revision_;
        dirty = history().saved() != history().head();
    }
    void undo(bool redo = false) { checkout(history().target(redo)); }
    Status load(bool schemaChanged = false) {
        std::error_code ec;
        if (!std::filesystem::exists(path_, ec) && !ec && !stamp_)
            return {};
        SceneFiles files;
        auto file = files.load<Project>(path_, validator(catalog), Editor::project.files().read);
        if (!file) return fail(file.error());
        const bool existing = stamp_.has_value() || dirty;
        if (auto result = syncStamp(); !result)
            return result;
        if (schemaChanged) versions_.clear();
        if (existing && !schemaChanged)
            store("Reload scenes");
        else
            history_.reset();
        files_ = std::move(files);
        const auto page = edit.page;
        edit = {std::move(*file)};
        if (schemaChanged && page >= 0 && std::size_t(page) < edit.data.scenes.size()) edit.page = page;
        if (Editor::project.files().active()) {
            Editor::project.files().preview(path_);
            Editor::project.files().preview(sceneFile());
        }
        ++revision_;
        for (const auto& [name, version] : versions_)
            if (version.initial != version.saved)
                edit.origins.emplace(name, version.saved);
        history_.markSaved();
        dirty = false;
        return {};
    }
    Status save(ProjectChanges::Progress progress = nullptr, void* context = nullptr) {
        if (auto result = edit.data.validate(validator(catalog)); !result)
            return result;
        for (const auto& scene : edit.data.scenes)
            if (auto result = NetworkAuthoring::validate(scene, catalog); !result) return result;
        if (auto result = verifySources(); !result) return result;
        auto commit = [&](auto writes) { return commitFiles(writes, progress, context); };
        if (auto result = files_.save(path_, edit.data, commit, Editor::project.files().read); !result)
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
