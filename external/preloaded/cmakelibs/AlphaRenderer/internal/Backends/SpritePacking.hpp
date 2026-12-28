#pragma once

#include "SpriteBatch.hpp"

namespace Alpha::Engine::Render {

// Share the packed bytes across streams. A revision belongs to one packer,
// not to a texture, material, frame slot or window.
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

// Per-buffer state. Buffer replacement and a direct (uncached) write both
// invalidate its contents, even when the next batch has the same revision.
class SpriteUpload {
    std::uint64_t revision_{};
    std::size_t offset_{};

public:
    void invalidate() { revision_ = 0; }

    void update(SpritePacking::Batch batch, std::size_t offset, auto write) {
        if (batch.instances.empty()) return invalidate();
        if (batch.revision == revision_ && offset == offset_) return;
        write(batch.instances);
        revision_ = batch.revision;
        offset_ = offset;
    }
};

}
