#pragma once

#include "SceneProject.hpp"
#include "SpriteData.hpp"

namespace Alpha::Engine::Authoring {
template<class Layout>
class SceneBuild {
    using Links = SceneLinks<Layout>;
    SpriteLibrary<typename Layout::SpriteClip> sprites_;
    std::vector<std::vector<typename Layout::Placement>> objects_;
    std::vector<std::vector<unsigned>> ids_;
    std::vector<typename Layout::Level> levels_;

  public:
    SceneBuild() = default;
    SceneBuild(const SceneBuild&) = delete;
    SceneBuild& operator=(const SceneBuild&) = delete;
    const auto& levels() const { return levels_; }
    Status prepare(const SceneProject<Layout>& project, const std::filesystem::path& assets) {
        sprites_.clear();
        levels_.clear();
        objects_.clear();
        ids_.clear();
        for (const auto& scene : project.scenes) {
            auto& entries = objects_.emplace_back();
            Links links;
            if (auto result = links.resolve(scene.objects); !result)
                return result;
            entries.reserve(scene.objects.size());
            auto& ids = ids_.emplace_back();
            ids.reserve(scene.objects.size());
            for (const auto& object : scene.objects) {
                const auto i = entries.size();
                entries.push_back(object.placement());
                ids.push_back(object.id > 0 ? unsigned(object.id) : unsigned(i + 1));
                entries.back().parent = links.parents[i];
                if (!object.spatial()) {
                    auto clip = sprites_.find(assets,object.material);
                    if (!clip) return fail(clip.error());
                    entries.back().clip = *clip;
                }
            }
            levels_.push_back({scene.name.c_str(), entries.data(), unsigned(entries.size()), scene.camera(),
                               scene.canvasWidth, scene.canvasHeight});
            if constexpr (requires { levels_.back().sourceIds; }) levels_.back().sourceIds = ids.data();
        }
        return {};
    }
};
}
