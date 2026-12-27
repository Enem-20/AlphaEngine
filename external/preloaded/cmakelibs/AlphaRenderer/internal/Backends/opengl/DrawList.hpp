#pragma once

#include "Programs.hpp"
#include "../SpriteBatch.hpp"

namespace Alpha::Engine::Render::GL {

struct Geometry {
    std::array<GLuint, 2> buffers{};
    GLsizei indexCount{};
    bool used{};
};

struct DrawRange {
    std::size_t end;
    std::size_t firstSampler;
    GLuint albedo;
    MaterialBlend blend;
    const ShaderDraw* shader;
    const Geometry* mesh;
    GLuint attributes{};
    std::size_t program{};
};

class DrawList {
    std::vector<DrawRange> ranges_;
    std::vector<GLuint> samplers_;
    std::size_t meshes_{};
    std::vector<const ShaderProgram*> programs_;

public:
    std::span<const DrawRange> ranges() const { return ranges_; }
    std::span<const GLuint> samplers() const { return samplers_; }
    std::span<const ShaderProgram* const> programs() const { return programs_; }
    std::size_t sprites() const { return ranges_.empty() ? 0 : ranges_.back().end - meshes_; }

    void clear() {
        ranges_.clear();
        samplers_.clear();
        meshes_ = 0;
        programs_.clear();
    }

    void append(std::span<const Quad> sorted, std::size_t i, std::span<const GLuint> textures,
                const Geometry* mesh, GLuint attributes) {
        const auto& item = sorted[i];
        auto extra = textures.subspan(1, item.shader ? item.shader->textures.size() : 0);
        auto sameShader = [&](const ShaderDraw& a, const ShaderDraw& b) {
            return a.program->version == b.program->version &&
                   std::ranges::equal(samplers().subspan(ranges_.back().firstSampler), extra) &&
                   std::ranges::equal(a.words, b.words);
        };
        if (!ranges_.empty() && compatibleSprites(sorted[i - 1], item, ranges_.back().albedo, textures[0], sameShader)) {
            ranges_.back().end = i + 1;
            return;
        }
        if (mesh) ++meshes_;
        std::size_t slot{};
        if (item.shader) {
            const auto* program = item.shader->program;
            if (programs_.empty() || programs_.back() != program) programs_.push_back(program);
            slot = programs_.size() - 1;
        }
        ranges_.push_back({i + 1, samplers_.size(), textures[0], item.blend, item.shader, mesh, attributes, slot});
        if (!extra.empty()) samplers_.insert(samplers_.end(), extra.begin(), extra.end());
    }
};

}
