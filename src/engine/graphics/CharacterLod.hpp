#pragma once

#include <Alpha/Contracts/ModelVertex.hpp>
#include <Alpha/Engine/AnimationMotion.hpp>
#include <cstdint>

namespace Alpha::Engine {

// Attach to the Animator. Every material slot of the character uses its decision.
struct CharacterLod {
    static constexpr auto type = "Alpha.CharacterLod.v1";
    enum class Level { Full, Reduced, Impostor };
    bool enabled{true};
    float reducedDistance{12}, impostorDistance{36};
    float width{1}, height{2};
    bool sharePose{true};
    char impostorMaterial[128]{};

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("enabled", v.enabled);
        visit("reducedDistance", v.reducedDistance);
        visit("impostorDistance", v.impostorDistance);
        visit("width", v.width);
        visit("height", v.height);
        visit("sharePose", v.sharePose);
        visit("impostorMaterial", v.impostorMaterial);
    }

    bool valid() const noexcept {
        return reducedDistance > 0 && impostorDistance > reducedDistance && impostorDistance <= 1.e18f &&
               width > 0 && width <= 1.e6f && height > 0 && height <= 1.e6f &&
               std::find(std::begin(impostorMaterial), std::end(impostorMaterial), '\0') != std::end(impostorMaterial);
    }

    Level select(Vec3 position, Vec3 eye) const noexcept {
        if (!enabled || !valid()) return Level::Full;
        const auto delta = Animation::motion::sub(eye, position);
        const auto square = Animation::motion::dot(delta, delta);
        if (!std::isfinite(square) || square < reducedDistance * reducedDistance) return Level::Full;
        if (impostorMaterial[0] && square >= impostorDistance * impostorDistance) return Level::Impostor;
        return Level::Reduced;
    }

    // The drawable is still transformed by its owner. Cancel its rotation in
    // local space and keep the original pivot at the centre of the feet.
    static constexpr std::uint32_t indices[]{0, 1, 2, 0, 2, 3};
    bool billboard(const Transform& object, Vec3 eye, std::span<ModelVertex> quad) const {
        using namespace Animation::motion;
        if (quad.size() < 4) return false;
        auto frame = Animation::Matrix::from(object);
        frame.origin = {};
        auto forward = unit(sub(eye, object.position));
        auto right = unit({forward.z, 0, -forward.x});
        if (!dot(right, right)) right = {1,0,0};
        auto up = cross(forward, right);
        Vec3 x, y;
        if (!frame.local(scale(right, width * .5f * std::abs(object.scale.x)), x) ||
            !frame.local(scale(up, height * std::abs(object.scale.y)), y)) return false;
        auto normal = unit(cross(x,y));
        if (!dot(normal,normal)) return false;
        auto vertex = [&](Vec3 p, float u, float v) -> ModelVertex {
            return {p.x, p.y, p.z, normal.x, normal.y, normal.z, u, v};
        };
        quad[0] = vertex(scale(x,-1), 0, 1);
        quad[1] = vertex(x, 1, 1);
        quad[2] = vertex({x.x+y.x, x.y+y.y, x.z+y.z}, 1, 0);
        quad[3] = vertex(sub(y,x), 0, 0);
        return true;
    }
};
}
