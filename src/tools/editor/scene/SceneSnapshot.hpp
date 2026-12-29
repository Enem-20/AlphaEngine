#pragma once
#include "Project.hpp"
#include "Surface.hpp"
#include <tuple>

namespace Editor {
namespace scene_snapshot {
inline auto fields(const Object& o) {
    return std::tuple_cat(std::tie(o.x,o.y,o.z,o.rx,o.ry,o.rz,o.width,o.height,o.depth,o.scaleX,o.scaleY,o.scaleZ,
                                  o.parts,o.color,o.material,o.model),
                          std::tuple{o.renderMask(),o.cameraMask(),o.channel(),o.cameraPriority()});
}
inline auto values(const Object& o) {
    return std::apply([](const auto&... fields) { return std::make_tuple(fields...); },fields(o));
}
// Cache the actual inputs rather than approximating selection with a default
// lens. Both the paint cache and the triangle picker must see bounds changes.
inline auto levelFields(std::size_t index, const auto& levels) {
    static const std::string empty;
    return std::tuple_cat(std::tuple{index,levels.radius,levels.mediumDistance,levels.distantDistance},
                          std::tie(levels.medium ? *levels.medium : empty, levels.distant ? *levels.distant : empty));
}
inline auto levelValues(std::size_t index, const auto& levels) {
    return std::apply([](const auto&... v){return std::make_tuple(v...);},levelFields(index,levels));
}
}
struct SceneSnapshot {
    std::vector<decltype(scene_snapshot::values(std::declval<const Object&>()))> objects;
    std::vector<decltype(scene_snapshot::levelValues(0,std::declval<const Object&>().meshLevels()))> levels;
    std::vector<std::pair<std::size_t, Object::Component>> primitives;
    std::array<float,6> camera{};
    int width{}, height{}, activeSelection{-1};
    std::vector<int> selection;
    std::uint64_t assets{};
    unsigned tiles{};
    static std::array<float,6> pose(const Transform& eye) {
        auto p=eye.position, r=eye.rotation;
        return {p.x,p.y,p.z,r.x,r.y,r.z};
    }
    bool matches(const Selection& edit, Box box, Transform eye, std::uint64_t revision, unsigned image) const {
        return tiles && tiles == image && activeSelection == edit.index && selection == edit.selection() &&
               matchesGeometry(edit, box, eye, revision);
    }
    bool matchesGeometry(const Selection& edit, Box box, Transform eye, std::uint64_t revision) const {
        if (assets != revision || width != box.w || height != box.h || pose(eye) != camera) return false;
        const auto& current = edit.data.scenes[edit.page].objects;
        if (current.size()!=objects.size()) return false;
        std::size_t p{}, l{};
        for (std::size_t i=0; i<current.size(); ++i) {
            if (scene_snapshot::fields(current[i]) != objects[i]) return false;
            const auto lod=current[i].meshLevels();
            if (lod.radius || lod.medium || lod.distant) {
                if (l>=levels.size() || scene_snapshot::levelFields(i,lod)!=levels[l]) return false;
                ++l;
            }
            if (auto* extra = current[i].extraPrimitive()) {
                if (p >= primitives.size() || primitives[p].first != i ||
                    primitives[p].second.fields != extra->fields || primitives[p].second.material != extra->material)
                    return false;
                ++p;
            }
        }
        return p == primitives.size() && l == levels.size();
    }
    void remember(Selection& edit, Box box, Transform eye, std::uint64_t revision, unsigned image) {
        tiles = image;
        activeSelection = edit.index;
        selection = edit.selection();
        rememberGeometry(edit, box, eye, revision);
    }
    void rememberGeometry(Selection& edit, Box box, Transform eye, std::uint64_t revision) {
        assets = revision;
        width = box.w;
        height = box.h;
        camera = pose(eye);
        objects.clear();
        primitives.clear();
        levels.clear();
        for (const auto& obj : edit.scene().objects) {
            if (auto* extra = obj.extraPrimitive()) primitives.emplace_back(objects.size(), *extra);
            const auto lod=obj.meshLevels();
            if (lod.radius || lod.medium || lod.distant)
                levels.push_back(scene_snapshot::levelValues(objects.size(),lod));
            objects.push_back(scene_snapshot::values(obj));
        }
    }
};
}
