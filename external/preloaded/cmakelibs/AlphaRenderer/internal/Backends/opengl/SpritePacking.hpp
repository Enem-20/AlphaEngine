#pragma once

#include "../SpriteBatch.hpp"

namespace Alpha::Engine::Render::GL {

// One staging vector for all windows. Each stream remembers which revision
// it actually uploaded. Draw state and texture bindings are resolved separately.
class SpritePacking {
    std::vector<SpriteInstance> instances_;
    std::uint64_t revision_{};

public:
    struct Batch {
        std::span<const SpriteInstance> instances;
        std::uint64_t revision;
    };

    Batch pack(std::span<const Quad> quads) {
        // Compare the exact GPU bytes, including the packed UVs of triangles.
        // After the first change just append the rest without comparing it.
        std::size_t matched{};
        auto next = quads.begin();
        for (; next != quads.end(); ++next) {
            if (next->mesh) continue;
            if (matched == instances_.size()) break;
            const SpriteInstance item(*next);
            if (std::memcmp(&instances_[matched], &item, sizeof(item)) != 0) break;
            ++matched;
        }
        if (matched == instances_.size() && next == quads.end()) return {instances_, revision_};

        instances_.erase(instances_.begin() + matched, instances_.end());
        instances_.reserve(quads.size());
        for (; next != quads.end(); ++next)
            if (!next->mesh) instances_.emplace_back(*next);
        return {instances_, ++revision_};
    }
};

}
