#pragma once

#include "PlayModules.hpp"
#include "UndoTree.hpp"
#include "SceneFiles.hpp"
#include "SpriteData.hpp"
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

inline bool materialPath(std::string_view path) {
    if (path.empty())
        return true;
    return path.size() < 160 && path.starts_with("materials/") && path.size() > 14 &&
           path.ends_with(".mat") && !path.contains("..") && !path.contains("//") && !path.contains("/./") &&
           std::ranges::none_of(path, [](unsigned char c) { return c < 32 || c == '\\' || c == ':' || c == ';'; });
}

inline bool originName(std::string_view key) {
    return key.size() > 12 && key.size() < 96 && key.ends_with(".origin.json") && !key.contains("..") &&
           std::ranges::none_of(key, [](unsigned char ch) {
               return ch < 32 || ch == '/' || ch == '\\' || ch == ':' || ch == ';';
           });
}

inline bool modelPath(std::string_view path) {
    return path.starts_with("models/") && path.size() < 96 &&
        (path.ends_with(".obj") || path.ends_with(".fbx") || path.ends_with(".amesh")) && !path.contains("..") &&
        !path.contains("//") && !path.contains("/./") &&
        std::ranges::none_of(path, [](unsigned char c) { return c < 32 || c == '\\' || c == ':' || c == ';'; });
}

struct Object {
    std::string name, role;
    int x{}, y{}, width{}, height{};
    std::string color;
    int z{}, depth{100}, rx{}, ry{}, rz{};
    std::vector<Gameplay::Layout::Component> components{};
    int id{}, parent{};
    std::string material{};
    std::string origin{};
    float scaleX{1}, scaleY{1}, scaleZ{1};
    std::string model{};
    bool spatial() const { return role == "Model" || role == "Cube" || role == "Camera" || role == "Pyramid"; }
    int cameraPriority() const {
        int priority{};
        for (const auto& component : components)
            if (component.type == "Camera3D")
                for (const auto& field : component.fields)
                    if (field.name == "priority") Gameplay::Layout::assign(priority, field.value);
        return priority;
    }
    void setCameraPriority(int priority) {
        using Gameplay::Layout::Component;
        auto it = std::ranges::find(components, std::string_view("Camera3D"), &Component::type);
        if (it == components.end())
            components.push_back({"Camera3D", {{"priority", double(priority)}}});
        else
            it->fields = {{"priority", double(priority)}};
    }

    unsigned rgb() const {
        unsigned result{};
        if (color.size() != 7 || color[0] != '#')
            return ~0u;
        auto end = color.data() + color.size();
        auto parsed = std::from_chars(color.data() + 1, end, result, 16);
        return parsed.ec == std::errc{} && parsed.ptr == end ? result : ~0u;
    }

    Gameplay::Layout::Placement placement() const {
        using Gameplay::Layout::Role;
        auto tint = rgb();
        auto kind = role == "Player"    ? Role::Player
                    : role == "Exit"    ? Role::Exit
                    : role == "Camera"  ? Role::Camera
                    : role == "Cube"    ? Role::Cube
                    : role == "Model"   ? Role::Model
                    : role == "Pyramid" ? Role::Pyramid
                                        : Role::Block;
        return {name.c_str(),
                kind,
                float(x),
                float(y),
                {float(width), float(height), std::uint8_t(tint >> 16), std::uint8_t(tint >> 8),
                 std::uint8_t(tint)},
                float(z),
                float(depth),
                {float(rx), float(ry), float(rz)},
                {scaleX, scaleY, scaleZ},
                -1,
                material.c_str(),
                components.data(),
                unsigned(components.size()), model.empty() ? nullptr : model.c_str()};
    }
};

struct Links {
    std::vector<int> parents, order;
    bool accepts(int child, int parent) const {
        for (int i = parent; i >= 0; i = parents[i])
            if (i == child)
                return false;
        return true;
    }
    Status resolve(const std::vector<Object>& objects) {
        int n = int(objects.size());
        std::unordered_map<int, int> indices;
        indices.reserve(n);
        for (int i = 0; i < n; ++i)
            if (objects[i].id <= 0 || !indices.emplace(objects[i].id, i).second)
                return fail("Invalid or duplicate object id");
        parents.resize(n);
        order.resize(n);
        std::vector<unsigned char> marks(n);
        for (int i = 0; i < n; ++i) {
            auto id = objects[i].parent;
            auto found = indices.find(id);
            if (id && found == indices.end())
                return fail("Missing parent of " + objects[i].name);
            parents[i] = id ? found->second : -1;
        }
        if (!Gameplay::Layout::hierarchyOrder(n, [&](int i) { return parents[i]; }, marks, order))
            return fail("Cannot parent an object to itself or its descendant");
        return {};
    }
    std::vector<int> branch(int root) const {
        std::vector<int> result;
        std::vector<bool> member(order.size());
        for (int i : order) {
            member[i] = i == root || (parents[i] >= 0 && member[parents[i]]);
            if (member[i])
                result.push_back(i);
        }
        return result;
    }
};

struct Scene {
    std::string name;
    std::vector<Object> objects;
    std::string unitAlias{};
    double unitScale{1};
    double display(int value) const { return value * unitScale / 100.; }
    bool stored(double value, int& result) const {
        double n = value * 100. / unitScale;
        if (!std::isfinite(n) || std::abs(n) > 100000)
            return false;
        result = int(std::round(n));
        return true;
    }
    int indexOf(int id) const {
        if (!id)
            return -1;
        auto it = std::ranges::find(objects, id, &Object::id);
        return it == objects.end() ? -1 : int(it - objects.begin());
    }
    int nextId() const {
        static thread_local std::minstd_rand source{std::random_device{}()};
        int id;
        do {
            id = int(source());
        } while (indexOf(id) >= 0);
        return id;
    }
    int append(Object object, int parent = -1) {
        object.id = nextId();
        object.parent = parent < 0 ? 0 : objects[parent].id;
        objects.push_back(std::move(object));
        return int(objects.size()) - 1;
    }
    bool canParent(int child, int parent) const {
        if (child < 0 || child >= int(objects.size()) || parent < -1 || parent >= int(objects.size()))
            return false;
        for (auto steps = objects.size(); parent != -1; --steps) {
            if (!steps || parent == child)
                return false;
            parent = indexOf(objects[parent].parent);
        }
        return true;
    }
    bool reparent(int child, int parent) {
        if (!canParent(child, parent))
            return false;
        objects[child].parent = parent < 0 ? 0 : objects[parent].id;
        return true;
    }
    bool canErase(int index) const {
        return objects[index].role != "Camera" ||
               std::ranges::count(objects, std::string_view("Camera"), &Object::role) > 1;
    }
    void erase(int index) {
        const auto& victim = objects[index];
        for (auto& item : objects)
            if (item.parent == victim.id)
                item.parent = victim.parent;
        objects.erase(objects.begin() + index);
    }
    std::vector<int> branch(int index) const {
        Links links;
        if (!links.resolve(objects))
            return {};
        return links.branch(index);
    }
    void move(const std::vector<int>& branch, int dx, int dy) {
        for (int i : branch) {
            auto& o = objects[i];
            dx = std::clamp(dx, (o.spatial() ? -100000 : 0) - o.x, (o.spatial() ? 100000 : 320) - o.x);
            dy = std::clamp(dy, (o.spatial() ? -100000 : 0) - o.y, (o.spatial() ? 100000 : 240) - o.y);
        }
        for (int i : branch) {
            objects[i].x += dx;
            objects[i].y += dy;
        }
    }
    int duplicate(int index) {
        Links links;
        if (!links.resolve(objects))
            return -1;
        auto group = links.branch(index);
        if (group.empty())
            return -1;
        std::vector<int> mapping(objects.size(), -1), copies;
        objects.reserve(objects.size() + group.size());
        int fresh = nextId();
        const bool sequential = fresh > 0 &&
                                group.size() <= unsigned(std::numeric_limits<int>::max() - fresh) &&
                                std::ranges::none_of(objects, [&](auto& obj) { return obj.id >= fresh; });
        for (int i : group) {
            auto copy = objects[i];
            const int parent = i == index ? links.parents[i] : mapping[links.parents[i]];
            copy.id = sequential ? fresh++ : nextId();
            copy.parent = parent < 0 ? 0 : objects[parent].id;
            mapping[i] = int(objects.size());
            objects.push_back(std::move(copy));
            copies.push_back(mapping[i]);
        }
        move(copies, spatial() ? 50 : 8, spatial() ? 0 : 8);
        return mapping[index];
    }
    Status propagate(const Scene& original) {
        if (std::ranges::none_of(objects, [](auto& o) { return o.parent != 0; }))
            return {};
        Links links;
        if (auto ok = links.resolve(objects); !ok)
            return ok;
        for (int i : links.order) {
            auto& o = objects[i];
            int p = links.parents[i];
            if (p < 0 || i >= int(original.objects.size()) || p >= int(original.objects.size()))
                continue;
            const auto& old = original.objects[i];
            if (old.parent != o.parent || old.id != o.id)
                continue;
            auto before = original.objects[p].placement().transform();
            auto after = objects[p].placement().transform();
            if (Gameplay::Layout::same(before, after))
                continue;
            auto pose = o.placement().transform();
            Gameplay::Layout::follow(pose, before, after);
            auto rounded = [](float v) { return int(std::round(std::clamp(v, -100001.f, 100001.f))); };
            const float unit = o.spatial() ? 100.f : 1.f;
            if (o.x == old.x)
                o.x = rounded(pose.position.x * unit);
            if (o.y == old.y)
                o.y = rounded(pose.position.y * unit);
            if (!o.spatial()) {
                if (o.rz == old.rz) o.rz = rounded(std::remainder(pose.rotation.z,360.f));
                continue;
            }
            if (o.z == old.z)
                o.z = rounded(pose.position.z * unit);
            if (o.rx == old.rx)
                o.rx = rounded(pose.rotation.x);
            if (o.ry == old.ry)
                o.ry = rounded(pose.rotation.y);
            if (o.rz == old.rz)
                o.rz = rounded(pose.rotation.z);
            if (o.role == "Camera")
                continue;
            if (o.width == old.width && o.scaleX == old.scaleX && o.width)
                o.scaleX = pose.scale.x / (o.width * .01f);
            if (o.height == old.height && o.scaleY == old.scaleY && o.height)
                o.scaleY = pose.scale.y / (o.height * .01f);
            if (o.depth == old.depth && o.scaleZ == old.scaleZ && o.depth)
                o.scaleZ = pose.scale.z / (o.depth * .01f);
        }
        return {};
    }
    int camera() const {
        Gameplay::Layout::CameraSelection selected;
        for (unsigned i = 0; i < objects.size(); ++i)
            if (objects[i].role == "Camera") selected.consider(i, objects[i].cameraPriority());
        return selected.index;
    }
    bool spatial() const { return std::ranges::any_of(objects, [](const auto& o) { return o.role == "Camera"; }); }
};

struct Project {
    std::vector<Scene> scenes;

    Status validate(const PlayApi* api) const {
        auto valid = [](const std::string& s) { return !s.empty() && s.size() <= 31 && !s.contains('\0'); };
        if (scenes.empty())
            return fail("Expected a scene");
        for (const auto& scene : scenes) {
            if (!valid(scene.name) || std::ranges::count(scenes, scene.name, &Scene::name) > 1)
                return fail("Invalid or duplicate scene name");
            Links links;
            if (auto result = links.resolve(scene.objects); !result)
                return result;
            if ((!scene.unitAlias.empty() && scene.unitAlias != "m" && scene.unitAlias != "ft") ||
                !(scene.unitScale >= .0001 && scene.unitScale <= 10000))
                return fail("Invalid unit settings");
            std::vector<bool> linked(scene.objects.size());
            for (int i : links.order) {
                const auto& object = scene.objects[i];
                const bool inherited = links.parents[i] >= 0 && linked[links.parents[i]];
                if (!object.origin.empty() && (!originName(object.origin) || inherited))
                    return fail("Invalid or nested Origin on " + object.name);
                linked[i] = inherited || !object.origin.empty();
            }
            const bool spatial = scene.spatial();
            for (const auto& o : scene.objects) {
                if (!valid(o.name) || o.rgb() > 0xffffff || spatial != o.spatial())
                    return fail("Invalid object in " + scene.name);
                for (float scale : {o.scaleX, o.scaleY, o.scaleZ})
                    if (!(scale >= .0001f && scale <= 10000.f) ||
                        ((!spatial || o.role == "Camera") && scale != 1.f))
                        return fail("Invalid scale on " + o.name);
                if (o.role == "Model" ? !modelPath(o.model) : !o.model.empty())
                    return fail("Invalid model on " + o.name);
                if (!materialPath(o.material) || (o.role == "Camera" && !o.material.empty()))
                    return fail("Invalid material on " + o.name);
                for (const auto& component : o.components) {
                    if (component.type == "Camera3D" && o.role != "Camera")
                        return fail("Camera3D requires a camera object");
                    if (!materialPath(component.material) ||
                        (!component.material.empty() && !component.type.starts_with("UI/")))
                        return fail("Invalid UI material on " + o.name);
                    if (component.type.contains('\0') ||
                        std::ranges::count(o.components, component.type,
                                           &Gameplay::Layout::Component::type) != 1)
                        return fail("Invalid or duplicate component in " + o.name);
                    if (auto status =
                            api ? api->validate(component) : Gameplay::Layout::configure(component, nullptr);
                        !status)
                        return fail(o.name + " / " + component.type + " - " + status.error());
                }
                if (spatial) {
                    for (int v : {o.x, o.y, o.z})
                        if (v < -100000 || v > 100000)
                            return fail("Position outside supported range");
                    for (int v : {o.rx, o.ry, o.rz})
                        if (v < -360 || v > 360)
                            return fail("Expected -360 to 360 degrees");
                    for (int v : {o.width, o.height, o.depth})
                        if (v < 1 || v > 10000)
                            return fail("Expected size from 0.01 to 100 units");
                    if (o.role == "Camera" && o.width > 179)
                        return fail("FOV must be 1 to 179 degrees");
                    continue;
                }
                if (o.rz < -360 || o.rz > 360 || o.x < 0 || o.x > 320 || o.y < 0 || o.y > 240 || o.width < 1 || o.width > 320 ||
                    o.height < 1 || o.height > 240)
                    return fail("Invalid object in " + scene.name + " / " + o.name);
                if (o.role != "Block" && o.role != "Player" && o.role != "Exit")
                    return fail("Invalid role");
            }
        }
        return {};
    }
};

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
        auto bytes = readDocumentFile(path_);
        if (!bytes)
            return fail(bytes.error());
        auto json = decodeDocument(*bytes, "json");
        if (!json)
            return fail(json.error());
        auto array = [](Value& value, const char* key) -> Alpha::Json::Array* {
            auto* fields = value.getIf<Alpha::Json::Object>();
            if (!fields || !fields->contains(key))
                return nullptr;
            return fields->at(key).getIf<Alpha::Json::Array>();
        };
        auto* scenes = array(*json, "scenes");
        if (!scenes)
            return fail("Expected scenes");
        SceneFiles files;
        if (auto result = files.resolve(path_.parent_path(), *scenes); !result)
            return result;
        for (auto& scene : *scenes) {
            auto* objects = array(scene, "objects");
            if (!objects)
                return fail("Expected objects");
            auto& settings = *scene.getIf<Alpha::Json::Object>();
            settings.try_emplace("unitAlias", "");
            settings.try_emplace("unitScale", 1.0);
            int ordinal = 0;
            for (auto& item : *objects) {
                auto* fields = item.getIf<Alpha::Json::Object>();
                if (!fields)
                    return fail("Expected an object");
                fields->try_emplace("id", ++ordinal);
                fields->try_emplace("parent", 0);
                fields->try_emplace("components", Alpha::Json::Array{});
                fields->try_emplace("material", "");
                fields->try_emplace("origin", "");
                fields->try_emplace("model", "");
                for (auto key : {"scaleX", "scaleY", "scaleZ"})
                    fields->try_emplace(key, 1.0);
                if (auto* entries = array(item, "components"))
                    for (auto& component : *entries)
                        if (auto* value = component.getIf<Alpha::Json::Object>())
                            value->try_emplace("material", "");
                auto* role = item.find("role");
                if (!role || (*role != "Block" && *role != "Player" && *role != "Exit"))
                    continue;
                for (auto key : {"z", "rx", "ry", "rz"})
                    fields->try_emplace(key, 0);
                fields->try_emplace("depth", 100);
            }
        }
        auto file = fromValue<Project>(*json);
        if (!file)
            return fail(file.error());
        if (auto result = file->validate(catalog); !result)
            return result;
        if (auto result = files.remember(*file); !result)
            return result;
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
        if (auto result = edit.data.validate(catalog); !result)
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

class PlaySession {
    SpriteLibrary sprites_;
    std::filesystem::path assets_;
    std::vector<std::vector<Gameplay::Layout::Placement>> objects_;
    std::vector<Gameplay::Layout::Level> levels_;
    PlayModules& modules_;
    PlayModules::Lease api_;
    std::unique_ptr<void, void (*)(void*)> game_{nullptr, [](void*) {}};
    std::string empty_;
    Alpha::Engine::FrameClock clock_;

  public:
    explicit PlaySession(PlayModules& modules,std::filesystem::path assets) : assets_(std::move(assets)), modules_(modules) {}
    bool paused{}, step{};
    unsigned frames{};
    bool playing() const { return bool(game_); }
    const char* name() const { return api_->scene(game_.get()); }
    int scene() const { return int(api_->index(game_.get())); }
    GameObject* object(Runtime& runtime, unsigned i) const { return api_->object(game_.get(), runtime, i); }
    void view(Gameplay::Layout::View value) { api_->view(game_.get(), value); }
    Status initialize(Runtime& runtime) {
        auto empty = runtime.serializeGame();
        if (!empty)
            return fail(empty.error());
        empty_ = std::move(*empty);
        return {};
    }
    Status play(Runtime& runtime, const Selection& edit) {
        if (playing())
            return fail("Already playing");
        auto api = modules_.acquire();
        if (!api)
            return fail(api.error());
        api_ = *api;
        if (auto result = edit.data.validate(api_.get()); !result)
            return result;
        sprites_.clear();
        levels_.clear();
        objects_.clear();
        for (const auto& scene : edit.data.scenes) {
            auto& entries = objects_.emplace_back();
            Links links;
            if (auto result = links.resolve(scene.objects); !result)
                return result;
            entries.reserve(scene.objects.size());
            for (const auto& object : scene.objects) {
                const auto i = entries.size();
                entries.push_back(object.placement());
                entries.back().parent = links.parents[i];
                if (!object.spatial()) {
                    auto clip = sprites_.find(assets_,object.material);
                    if (!clip) return fail(clip.error());
                    entries.back().clip = *clip;
                }
            }
            levels_.push_back({scene.name.c_str(), entries.data(), unsigned(entries.size()), scene.camera()});
        }
        paused = step = false;
        frames = 0;
        game_ = {api_->create(levels_.data(), unsigned(levels_.size()), edit.page), api_->destroy};
        if (!game_)
            return fail("Cannot create game instance");
        if (auto status = runtime.beginGameScope(); !status) {
            game_.reset();
            return status;
        }
        auto started = api_->start(game_.get(), runtime);
        if (!started) {
            if (auto cleanup = stop(runtime); !cleanup) return cleanup;
        }
        return started;
    }
    Status stop(Runtime& runtime) {
        if (!playing()) return {};
        if (auto status = runtime.jobs().waitIdle(); !status) return status;
        if (auto status = runtime.deserializeGame(empty_); !status) return status;
        game_.reset();
        if (auto status = runtime.endGameScope(); !status) return status;
        api_.reset();
        return {};
    }
    Status tick(Runtime& runtime) {
        if (!playing())
            return runtime.tick(0.f, false);
        float dt = clock_.tick(!frames || paused);
        if (paused && !step) {
            if (auto result = api_->paint(game_.get(), runtime); !result)
                return result;
            return runtime.tick(0.f, false);
        }
        step = false;
        ++frames;
        return api_->frame(game_.get(), runtime, dt);
    }
};

}
