#pragma once

#include "../SpriteBatch.hpp"
#include "../MeshBatch.hpp"

namespace Alpha::Engine::Render::GL {

struct Geometry {
    std::array<unsigned, 2> buffers{};
    int indexCount{};
    bool used{};
    std::uint64_t bytes{};
};

struct DrawRange {
    std::size_t end;
    std::size_t firstSampler;
    unsigned albedo;
    MaterialBlend blend;
    const ShaderDraw* shader;
    const Geometry* mesh;
    unsigned attributes{};
    unsigned shadowSlot{};
    std::size_t program{};
};

class DrawList {
    std::vector<DrawRange> ranges_;
    std::vector<unsigned> samplers_;
    std::vector<const ShaderProgram*> programs_;
    std::vector<const ShadowPlan*> shadows_;
    std::vector<const Geometry*> casters_;
    std::vector<unsigned> masks_;
    std::vector<unsigned> skins_;

public:
    std::span<const DrawRange> ranges() const { return ranges_; }
    std::span<const unsigned> samplers() const { return samplers_; }
    std::span<const ShaderProgram* const> programs() const { return programs_; }
    std::span<const ShadowPlan* const> shadows() const { return shadows_; }
    std::span<const Geometry* const> casters() const { return casters_; }
    void addCaster(const Geometry* geometry) { casters_.push_back(geometry); }
    std::span<const unsigned> masks() const { return masks_; }
    void addMask(unsigned texture) { masks_.push_back(texture); }
    std::span<const unsigned> skins() const { return skins_; }
    void addSkin(unsigned attributes) { skins_.push_back(attributes); }

    void clear() {
        ranges_.clear();
        samplers_.clear();
        programs_.clear();
        shadows_.clear();
        casters_.clear();
        masks_.clear();
        skins_.clear();
    }

    std::size_t append(std::span<const Quad> sorted, std::size_t i, std::span<const unsigned> textures,
                       const Geometry* mesh, unsigned attributes) {
        const auto& item = sorted[i];
        auto end = i + 1;
        if (!item.shader && !item.mesh) {
            while (end < sorted.size() && sorted[end].filter == item.filter &&
                   compatibleSprites(item, sorted[end], item.texture, sorted[end].texture)) ++end;
        }
        if (mesh && !attributes && !ranges_.empty() && ranges_.back().mesh == mesh &&
            !ranges_.back().attributes && compatibleMeshes(sorted[i - 1], item, ranges_.back().albedo, textures[0])) {
            ranges_.back().end = end;
            return end;
        }
        auto extra = textures.subspan(1, item.shader ? item.shader->textures.size() : 0);
        auto sameShader = [&](const ShaderDraw& a, const ShaderDraw& b) {
            return a.program->version == b.program->version && a.shadows == b.shadows &&
                   std::ranges::equal(samplers().subspan(ranges_.back().firstSampler), extra) &&
                   std::ranges::equal(a.words, b.words);
        };
        if (!ranges_.empty() && compatibleSprites(sorted[i - 1], item, ranges_.back().albedo, textures[0], sameShader)) {
            ranges_.back().end = end;
            return end;
        }
        std::size_t slot{};
        unsigned shadowSlot{};
        if (item.shader) {
            const auto* program = item.shader->program;
            if (programs_.empty() || programs_.back() != program) programs_.push_back(program);
            slot = programs_.size() - 1;
            if (const auto* plan = item.shader->shadows) {
                const auto it = std::ranges::find(shadows_, plan);
                shadowSlot = static_cast<unsigned>(it - shadows_.begin());
                if (it == shadows_.end()) shadows_.push_back(plan);
            }
        }
        ranges_.push_back({end, samplers_.size(), textures[0], item.blend, item.shader, mesh, attributes, shadowSlot, slot});
        if (!extra.empty()) samplers_.insert(samplers_.end(), extra.begin(), extra.end());
        return end;
    }
};

}
