#pragma once

#include "SceneAdditions.hpp"
#include "SpriteData.hpp"
#include <algorithm>
#include <memory>
#include <new>

namespace Alpha::Engine::Authoring {
template<class Layout>
class SceneBuild {
    using Links = SceneLinks<Layout>;
    using Level = typename Layout::Level;
    using Check = Status (*)(const typename Layout::Component&);
    SceneAdditions<Layout> additions_;
    SpriteLibrary<typename Layout::SpriteClip> sprites_;
    std::vector<std::vector<typename Layout::Placement>> objects_;
    std::vector<std::vector<unsigned>> ids_;
    std::vector<Level> levels_;
    static auto indexStorage() {
        if constexpr (requires { typename Level::Index; })
            return std::unique_ptr<typename Level::Index[]>{};
        else return nullptr;
    }
    decltype(indexStorage()) indexes_{};

  public:
    SceneBuild() = default;
    SceneBuild(const SceneBuild&) = delete;
    SceneBuild& operator=(const SceneBuild&) = delete;
    const auto& levels() const { return levels_; }
    Status validateAdditions(Check check) const { return additions_.validate(check); }
    Status prepare(const SceneProject<Layout>& project, const std::filesystem::path& assets,
                   const std::filesystem::path& generated = {}, Check check = nullptr) {
        sprites_.clear();
        levels_.clear();
        indexes_ = nullptr;
        objects_.clear();
        ids_.clear();
        if (auto result = additions_.load(project, generated, check); !result) return result;
        for (const auto& scene : project.scenes) {
            auto& entries = objects_.emplace_back();
            Links links;
            if (auto result = links.resolve(scene.objects); !result)
                return result;
            const auto extra = additions_.forScene(scene.name);
            entries.reserve(scene.objects.size() + extra.size());
            auto& ids = ids_.emplace_back();
            const auto count = unsigned(scene.objects.size() + extra.size());
            ids.reserve(count);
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
            // Append after authored entries so inspector indices never shift.
            for (const auto& object : extra) {
                entries.push_back(object.placement());
                ids.push_back(unsigned(object.id));
            }
            levels_.push_back({scene.name.c_str(), entries.data(), unsigned(entries.size()), scene.camera(),
                               scene.canvasWidth, scene.canvasHeight});
            auto& level = levels_.back();
            if constexpr (requires { level.sourceIds; }) level.sourceIds = ids.data();
        }
        // Only large levels need cache state. The table itself is built on
        // the first non-empty lookup, even for references assigned in Play.
        if constexpr (requires(Level& level) { level.sourceIndex; Level::Index::capacity(level.count); }) {
            const auto eligible = [](const Level& level) { return Level::Index::capacity(level.count) != 0; };
            const auto n = std::ranges::count_if(levels_, eligible);
            if (n) {
                indexes_.reset(new (std::nothrow) typename Level::Index[n]);
                if (auto* next = indexes_.get())
                    for (auto& level : levels_)
                        if (eligible(level)) level.sourceIndex = next++;
            }
        }
        return {};
    }
};
}
