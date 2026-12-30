#pragma once

#include <Alpha/Contracts/ModelVertex.hpp>
#include <Alpha/Engine/AnimationSkin.hpp>
#include <Alpha/Engine/Camera3D.hpp>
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
    bool autoImpostor{true}, screenSize{};
    float reducedScreen{.15f}, impostorScreen{.05f};
    // Opt in to CPU morphing. An existing character may remain in the
    // transition band for the entire scene, even with a stationary camera.
    float transition{};

    static constexpr void editorFields(auto& v, auto&& visit) {
        visit("enabled", v.enabled);
        visit("reducedDistance", v.reducedDistance);
        visit("impostorDistance", v.impostorDistance);
        visit("width", v.width);
        visit("height", v.height);
        visit("sharePose", v.sharePose);
        visit("impostorMaterial", v.impostorMaterial);
        visit("autoImpostor", v.autoImpostor);
        visit("screenSize", v.screenSize);
        visit("reducedScreen", v.reducedScreen);
        visit("impostorScreen", v.impostorScreen);
        visit("transition", v.transition);
    }

    bool valid() const noexcept {
        return reducedDistance > 0 && impostorDistance > reducedDistance && impostorDistance <= 1.e18f &&
               width > 0 && width <= 1.e6f && height > 0 && height <= 1.e6f &&
               impostorScreen>0 && impostorScreen<reducedScreen && reducedScreen<=1 &&
               transition>=0 && transition<=.5f &&
               std::find(std::begin(impostorMaterial), std::end(impostorMaterial), '\0') != std::end(impostorMaterial);
    }

    struct Lens {
        Vec3 back{0,0,1};
        float focal{.866025404f};
        Lens() = default;
        Lens(Vec3 rotation,float degrees) {
            if (rotation.x || rotation.y || rotation.z) back=Animation::Matrix::from({{},rotation}).z;
            if (degrees!=60 && Camera3D::validFov(degrees)) {
                const float half=degrees*.00872664626f;
                focal=.5f*std::cos(half)/std::sin(half);
            }
        }
    };
    struct Decision {
        Level level{};
        float mix{};
    };

    // Vertical coverage as a fraction of the viewport. Projected height
    // depends on depth along the camera axis, not the radial distance.
    float coverage(const Transform& object,Vec3 eye,const Lens& lens) const noexcept {
        using namespace Animation::motion;
        const float depth=dot(sub(eye,object.position),lens.back);
        return depth>0 ? height*std::abs(object.scale.y)*lens.focal/depth : 0;
    }

    Decision choose(const Transform& object,Vec3 eye,const Lens& lens,bool atlas) const noexcept {
        if (!enabled || !valid()) return {};
        using namespace Animation::motion;
        const bool sprite=impostorMaterial[0] || (autoImpostor && atlas);
        auto ease=[](float t){ return t*t*(3-2*t); };
        if (screenSize) {
            const float size=coverage(object,eye,lens);
            if (!(size>0)) return {};
            if (sprite && size<=impostorScreen) return {Level::Impostor};
            auto fade=[&](float threshold,float range) {
                const float diff=size-threshold;
                return range>0 && diff<range ? ease(1-diff/range) : 0.f;
            };
            if (size<=reducedScreen)
                return {Level::Reduced,sprite ? fade(impostorScreen,std::min(impostorScreen*transition,reducedScreen-impostorScreen)) : 0};
            return {Level::Full,fade(reducedScreen,reducedScreen*transition)};
        }
        const auto delta=sub(eye,object.position);
        const float square=dot(delta,delta);
        if (!std::isfinite(square)) return {};
        if (sprite && square>=impostorDistance*impostorDistance) return {Level::Impostor};
        if (!transition) return {square>=reducedDistance*reducedDistance ? Level::Reduced : Level::Full};
        auto fade=[&](float threshold,float lower) {
            const float start=std::max(lower,threshold*(1-transition));
            return square>start*start ? ease((square-start*start)/(threshold*threshold-start*start)) : 0.f;
        };
        if (square>=reducedDistance*reducedDistance)
            return {Level::Reduced,sprite ? fade(impostorDistance,reducedDistance) : 0};
        return {Level::Full,fade(reducedDistance,0)};
    }
    Level select(Vec3 position,Vec3 eye) const noexcept {
        return choose(Transform{position},eye,Lens{},false).level;
    }

    // The drawable is still transformed by its owner. Cancel its rotation in
    // local space and keep the original pivot at the centre of the feet.
    static constexpr std::uint32_t indices[]{0, 1, 2, 0, 2, 3};
    bool billboard(const Transform& object, Vec3 eye, std::span<ModelVertex> quad,
                   const Animation::CharacterAtlas* atlas=nullptr, unsigned* angle=nullptr) const {
        using namespace Animation::motion;
        if (quad.size() < 4) return false;
        auto frame = Animation::Matrix::from(object);
        frame.origin = {};
        auto forward = unit(sub(eye, object.position));
        auto right = unit({forward.z, 0, -forward.x});
        if (!dot(right, right)) right = {1,0,0};
        auto up = cross(forward, right);
        Vec3 x, y;
        const float w=atlas ? atlas->width : width;
        const float h=atlas ? atlas->height : height;
        if (!frame.local(scale(right, w * .5f * std::abs(object.scale.x)), x) ||
            !frame.local(scale(up, h * std::abs(object.scale.y)), y)) return false;
        auto normal = unit(cross(x,y));
        if (!dot(normal,normal)) return false;
        unsigned cell{};
        Vec3 origin{};
        if (atlas) {
            Vec3 local;
            if (!frame.local(forward,local)) return false;
            cell=Animation::CharacterAtlas::angle(local);
            if (angle) *angle=cell;
            origin=scale(y,atlas->bottom/h);
        }
        auto vertex = [&](Vec3 p, float u, float v) -> ModelVertex {
            if (atlas) {
                u=(cell%atlas->columns+u)/atlas->columns;
                v=(cell/atlas->columns+v)/atlas->rows;
            }
            return {p.x+origin.x,p.y+origin.y,p.z+origin.z,normal.x, normal.y, normal.z, u, v};
        };
        quad[0] = vertex(scale(x,-1), 0, 1);
        quad[1] = vertex(x, 1, 1);
        quad[2] = vertex({x.x+y.x, x.y+y.y, x.z+y.z}, 1, 0);
        quad[3] = vertex(sub(y,x), 0, 0);
        return true;
    }
};
}

namespace Alpha::Engine::Animation {

// Applied only in a narrow transition band. The high-detail index stream is
// kept until every collapsed triangle has zero area. The ordinary hardware
// vertex stream remains immutable outside the band.
struct CharacterMorph {
    static bool reduce(std::span<ModelVertex> vertices, const Skin& reduced,
                       std::span<const unsigned> remap, std::span<const unsigned> sourceBones,
                       std::span<const Pose> pose, std::span<Matrix> scratch, float mix) {
        if (scratch.size()<reduced.joints.size() || sourceBones.size()!=reduced.joints.size() ||
            (!remap.empty() && remap.size()!=vertices.size())) return false;
        for (unsigned i=0;i<reduced.joints.size();++i) {
            if (sourceBones[i]>=pose.size()) return false;
            scratch[i]=pose[sourceBones[i]].world.child(reduced.joints[i].inverse);
        }
        for (unsigned i=0;i<vertices.size();++i) {
            const auto index=remap.empty() ? i : remap[i];
            if (index>=reduced.vertices.size() || index>=reduced.weights.size()) return false;
            const auto& v=reduced.vertices[index];
            const auto& w=reduced.weights[index];
            Vec3 target{};
            for (unsigned k=0;k<4;++k) if (w.values[k]) {
                if (w.joints[k]>=reduced.joints.size()) return false;
                const auto p=scratch[w.joints[k]].point({v.x,v.y,v.z});
                target.x+=p.x*w.values[k]; target.y+=p.y*w.values[k]; target.z+=p.z*w.values[k];
            }
            auto& p=vertices[i];
            p.x+=(target.x-p.x)*mix;
            p.y+=(target.y-p.y)*mix;
            p.z+=(target.z-p.z)*mix;
            p.u+=(v.u-p.u)*mix;
            p.v+=(v.v-p.v)*mix;
        }
        return true;
    }

    // Ease the animated mesh toward the same pose and orthographic
    // projection used to bake the directional atlas.
    static bool flatten(std::span<ModelVertex> vertices, const Skin& skin, const auto& rig,
                        std::span<Matrix> scratch, const CharacterLod& lod, const CharacterAtlas* atlas,
                        const Transform& world, Vec3 eye, float mix) {
        if (vertices.size()!=skin.vertices.size() || vertices.size()!=skin.weights.size() ||
            scratch.size()<skin.joints.size()) return false;
        ModelVertex quad[4];
        unsigned angle{};
        if (!lod.billboard(world,eye,quad,atlas,&angle)) return true;
        for (unsigned i=0;i<skin.joints.size();++i) {
            const auto& joint=skin.joints[i];
            auto m=joint.inverse;
            int bone=int(joint.bone);
            for (unsigned n=0;bone>=0;++n) {
                if (n>=rig.bones.size() || unsigned(bone)>=rig.bones.size()) return false;
                m=Matrix::from(rig.bones[bone].bind).child(m);
                bone=rig.bones[bone].parent;
            }
            scratch[i]=m;
        }
        auto point=[&](unsigned i){return Vec3{quad[i].x,quad[i].y,quad[i].z};};
        const auto right=motion::scale(motion::sub(point(1),point(0)),1/(atlas ? atlas->width : lod.width));
        const auto up=motion::scale(motion::sub(point(3),point(0)),1/(atlas ? atlas->height : lod.height));
        const auto view=CharacterAtlas::views[angle];
        for (unsigned i=0;i<vertices.size();++i) {
            const auto& v=skin.vertices[i];
            const auto& w=skin.weights[i];
            float x=0,y=0;
            for (unsigned k=0;k<4;++k) if (w.values[k]) {
                if (w.joints[k]>=skin.joints.size()) return false;
                const auto p=scratch[w.joints[k]].point({v.x,v.y,v.z});
                x+=(p.x*view.z-p.z*view.x)*w.values[k];
                y+=p.y*w.values[k];
            }
            auto& p=vertices[i];
            p.x+=(right.x*x+up.x*y-p.x)*mix;
            p.y+=(right.y*x+up.y*y-p.y)*mix;
            p.z+=(right.z*x+up.z*y-p.z)*mix;
        }
        return true;
    }
};
}
