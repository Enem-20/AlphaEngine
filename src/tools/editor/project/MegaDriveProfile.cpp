#include "MegaDriveProfile.hpp"
#include <array>
#include <cmath>

namespace Editor {
namespace {
namespace fs = std::filesystem;
using Value = Alpha::Json::Value;

bool file(const fs::path& path) {
    std::error_code ec;
    return fs::is_regular_file(fs::symlink_status(path, ec));
}

Result<Value> readJson(const EditorProject& project, const fs::path& path) {
    std::error_code ec;
    if (fs::file_size(path, ec) > 1024 * 1024 || ec) return fail("Cannot read Mega Drive profile");
    auto source = project.files().read(path);
    if (!source) return fail(source.error());
    return Alpha::Json::Codec{}.parse(*source);
}

bool legacyRelease(const EditorProject& project) {
    if (file(project.root / "megadrive/Build.cmake")) return true;
    const auto path = project.root / "game.releases.json";
    if (!file(path)) return false;
    auto doc = readJson(project, path);
    auto* platforms = doc ? doc->find("platforms") : nullptr;
    auto* list = platforms ? platforms->getIf<Alpha::Json::Array>() : nullptr;
    if (list) for (const auto& item : *list) {
        auto* name = item.getIf<std::string>();
        if (name && *name == "megadrive") return true;
    }
    return false;
}

Status parse(MegaDriveProfile& profile, const fs::path& root, const Value& doc) {
    auto* field = doc.find("scene");
    auto* scene = field ? field->getIf<std::string>() : nullptr;
    if (!scene || scene->empty()) return fail("Missing scene path");
    auto relative = fs::path(std::u8string(scene->begin(), scene->end())).lexically_normal();
    if (relative.has_root_path() || relative.empty() || *relative.begin() == ".." ||
        relative.extension() != ".json") return fail("Expected a local JSON scene");
    profile.scene = (root / relative).lexically_normal();
    if (auto* value = doc.find("adapter")) {
        auto* adapter = value->getIf<std::string>();
        if (!adapter) return fail("Expected adapter path");
        profile.adapter = !adapter->empty();
    }
    if (auto* value = doc.find("capacity")) {
        auto* n = value->getIf<std::int64_t>();
        if (!n || *n < 1 || *n > 65535)
            return fail("Capacity must be 1..65535");
        profile.capacity = unsigned(*n);
    }
    auto list = [&](const char* key, MegaDriveProfile::Names& names) {
        auto* node = doc.find(key);
        if (!node) return true;
        auto* array = node->getIf<Alpha::Json::Array>();
        if (!array) return false;
        for (const auto& item : *array) {
            auto* name = item.getIf<std::string>();
            if (!name || name->empty() || std::ranges::contains(names, *name)) return false;
            names.push_back(*name);
        }
        return true;
    };
    if (!list("components", profile.components) || !list("baked", profile.baked) ||
        !list("systems", profile.systems) || !list("actors", profile.actors) || !list("omitted", profile.omitted))
        return fail("Use unique type names");
    for (const auto& type : profile.omitted) {
        if (std::ranges::contains(profile.components, type) || std::ranges::contains(profile.baked, type) ||
            std::ranges::contains(profile.actors, type)) return fail("Conflicting omitted / " + type);
    }
    return {};
}
}

std::optional<MegaDriveProfile> MegaDriveProfile::read(const EditorProject& project) {
    if (project.root.empty()) return {};
    const auto path = project.root / "game.megadrive.json";
    MegaDriveProfile profile;
    if (!file(path)) {
        if (!legacyRelease(project)) return {};
        profile.legacy = true;
        return profile;
    }
    auto doc = readJson(project, path);
    if (!doc) profile.error = "Invalid game.megadrive.json";
    else if (auto result = parse(profile, project.root, *doc); !result) profile.error = result.error();
    return profile;
}

MegaDriveProfile::Support MegaDriveProfile::support(std::string_view type) const {
    if (error.empty() && std::ranges::contains(omitted, type)) return Support::Omitted;
    if (type.starts_with("Lua/") || type.starts_with("UI/") || type == "Transform3D" ||
        type == "Primitive3D" || type == "MeshRenderer" || type == "Camera3D" ||
        type == "SplitScreen" || ComponentSource::networkSettings(type) ||
        Authoring::SceneSchema::requiresSpatialObject(type))
        return Support::Unsupported;
    if (!error.empty() || legacy) return Support::Unmapped;
    if (std::ranges::contains(components, type)) return Support::Shared;
    if (std::ranges::contains(baked, type)) return Support::Baked;
    if (type == "Transform" || type == "Transform2D" || type == "Rectangle" || type == "Group" ||
        (!adapter && (type == "Sprite" || type == "Collider2D"))) return Support::Core;
    return Support::Unmapped;
}

MegaDriveReport MegaDriveReport::inspect(const MegaDriveProfile& target, const Scene& scene,
                                         const std::filesystem::path& path) {
    using Support = MegaDriveProfile::Support;
    MegaDriveReport out;
    auto add = [&](int index, Level level, std::string message) {
        out.errors += level == Level::Error;
        out.warnings += level == Level::Warning;
        out.findings.push_back({index, level, std::move(message)});
    };
    if (!target.error.empty()) {
        add(-1, Level::Error, target.error);
        return out;
    }
    if (!target.scene.empty() && path.lexically_normal() != target.scene) {
        out.otherScene = true;
        add(-1, Level::Note, "Scene outside cartridge");
        return out;
    }
    if (target.legacy) add(-1, Level::Note, "Legacy port / check adapter");
    if (scene.canvasWidth > 32767 || scene.canvasHeight > 32767)
        add(-1, Level::Error, "Canvas exceeds 32767 px");
    else if (scene.canvasWidth > 320 || scene.canvasHeight > 224)
        add(-1, Level::Warning, "Canvas cropped to 320 x 224");

    std::vector<int> roots, excluded;
    for (int i = 0; i < int(scene.objects.size()); ++i)
        if (NetworkAuthoring::find(scene.objects[i], "NetworkPrefab")) roots.push_back(i);
    if (!roots.empty()) {
        Links links;
        if (auto status = links.resolve(scene.objects); !status) {
            add(-1, Level::Error, "Invalid scene hierarchy");
            return out;
        }
        excluded = links.branchOwners(roots);
    }
    // Each converted actor uses two vertically stacked hardware sprites.
    // This estimate is for the authored pose, before runtime spawns and motion.
    std::array<unsigned, 224> lines{};
    const bool custom = target.adapter || target.legacy;
    for (int i = 0; i < int(scene.objects.size()); ++i) {
        const auto& object = scene.objects[i];
        if (!excluded.empty() && excluded[i] >= 0) {
            ++out.excluded;
            if (excluded[i] == i) add(i, Level::Warning, "Network prefab skipped");
            continue;
        }
        bool shared{}, actor{}, group{};
        for (const auto& c : object.components) {
            group |= c.type == "Group";
            actor |= custom ? std::ranges::contains(target.actors, c.type) : c.type == "Sprite";
            switch (target.support(c.type)) {
            case Support::Shared:
                shared = true;
                for (const auto& field : c.fields)
                    if (field.text) add(i, Level::Error, "Use scalar / " + c.type + "." + field.name);
                break;
            case Support::Omitted: ++out.omitted; break;
            case Support::Unsupported: add(i, Level::Warning, "No runtime / " + c.type); break;
            case Support::Unmapped:
                if (!target.legacy) add(i, Level::Warning, "Unmapped / " + c.type);
                break;
            default: break;
            }
        }
        if (object.spatial()) add(i, Level::Error, "Needs 2D transform");
        const bool drawable = custom || (!group && object.renderable());
        actor &= drawable;
        if (shared || actor) {
            ++out.shared;
            if (target.capacity && out.shared > target.capacity)
                add(i, Level::Error, "Object pool full");
        }
        if (!drawable) continue;
        if (!object.spatial() && (object.rx || object.ry || object.rz))
            add(i, custom ? Level::Warning : Level::Error, "Remove rotation");
        if (!actor) continue;
        ++out.actors;
        const auto w = std::round(double(object.width) * object.scaleX);
        const auto h = std::round(double(object.height) * object.scaleY);
        if (!(w > 0 && h > 0 && w <= 16 && h <= 32))
            add(i, custom ? Level::Warning : Level::Error, "Actor needs 1..16 x 1..32 px");
        if (out.actors == 41) add(i, Level::Warning, "Over 80 sprites if all drawn");
        if (out.actors == 192) add(i, Level::Warning, "Over 191 actor frames");
        auto y = std::int64_t(object.y) + (224 - scene.canvasHeight) / 2;
        bool crowded{};
        for (auto row = std::max<std::int64_t>(0, y - 16); row < 224 && row < y + 16; ++row)
            if (++lines[row] == 21) crowded = true;
        if (crowded) add(i, Level::Warning, "Over 20 sprites on a line");
    }
    return out;
}
}
