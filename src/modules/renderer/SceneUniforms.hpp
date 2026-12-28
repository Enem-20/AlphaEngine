#pragma once
#include "SceneProjection.hpp"
#include <bit>

namespace Alpha::Engine::Render {

// Opt-in object uniforms for any material. Keep projection data per view, never per instance.
class SceneUniforms {
    std::array<std::size_t,3> world_{SIZE_MAX,SIZE_MAX,SIZE_MAX};
    std::size_t eye_{SIZE_MAX}, target_{SIZE_MAX};
    std::string_view input_;
    bool worldRequested_{};

    static void put(ShaderDraw& draw, std::size_t slot, unsigned channel, float value) {
        if (slot != SIZE_MAX) draw.words[slot + channel] = std::bit_cast<std::uint32_t>(value);
    }
public:
    explicit SceneUniforms(const ShaderProgram* program) {
        if (!program) return;
        for (const auto& field : program->fields) {
            if (field.kind != ShaderKind::Vec4 || field.count != 1 || field.rows != 1 || field.stride) continue;
            const std::string_view name(field.name);
            if (name == "sceneEye") eye_ = field.index;
            if (name.starts_with("sceneInput_")) {
                input_ = name.substr(11);
                target_ = field.index;
            }
            if (name == "sceneWorldX" || name == "sceneWorldY" || name == "sceneWorldZ") {
                world_[name.back()-'X'] = field.index;
                worldRequested_ = true;
            }
        }
    }
    bool active() const { return worldRequested_ || eye_ != SIZE_MAX || target_ != SIZE_MAX; }
    void apply(Quad& quad, ShaderDraw& draw, const SceneProjections& views, std::span<const ScenePass> passes) const {
        if (target_ != SIZE_MAX && quad.pass < passes.size()) {
            const auto& textures = passes[quad.pass].textures;
            const auto found = std::ranges::find(textures, input_);
            if (found != textures.end()) {
                auto slot = static_cast<std::uint32_t>(found - textures.begin());
                if (quad.renderTexture == UINT32_MAX) quad.renderTexture = slot;
                put(draw, target_, 0, quad.renderTexture == slot ? 1.f : 0.f);
            } else put(draw, target_, 0, 0.f);
        }
        if (!quad.world()) return;
        const auto& projection = views.camera(quad.pass);
        const auto& [axes, eye, focal] = projection;
        if (eye_ != SIZE_MAX) {
            put(draw, eye_, 0, eye.x);
            put(draw, eye_, 1, eye.y);
            put(draw, eye_, 2, eye.z);
        }
        if (!worldRequested_ || !(focal > 0 && views.viewport.scale > 0)) return;
        // Invert the same affine camera axes used for rasterization, before perspective division.
        const auto& mesh = *quad.mesh;
        const float inverse = 1.f / (focal * views.viewport.scale);
        for (int i = 0; i < 4; ++i) {
            const float z = -mesh.rowW[i];
            const float x = (mesh.rowX[i] + z * views.viewport.x) * inverse;
            const float y = -(mesh.rowY[i] + z * views.viewport.y) * inverse;
            auto component = [&](float Vec3::*field) {
                return x*(axes[0].*field) + y*(axes[1].*field) + z*(axes[2].*field) + (i == 3 ? eye.*field : 0.f);
            };
            put(draw, world_[0], i, component(&Vec3::x));
            put(draw, world_[1], i, component(&Vec3::y));
            put(draw, world_[2], i, component(&Vec3::z));
        }
    }
};
}
