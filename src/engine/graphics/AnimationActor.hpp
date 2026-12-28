#pragma once
#include <Alpha/Engine/Animator.hpp>
#include <Alpha/Engine/SkinnedMeshRenderer.hpp>
#include <Alpha/Engine/AnimationSkin.hpp>
#include <Alpha/Engine/AnimationPhysics.hpp>
#include <Alpha/Engine/Drawable.hpp>
#if ALPHA_SCENE_ADVANCED_PHYSICS
#include <Alpha/Engine/AdvancedPhysics.hpp>
#endif

namespace Alpha::Engine::Animation {
struct Part {
    Skin skin;
    const char* shader{};
    const char* material{};
    const char* materialPath(const SkinnedMeshRenderer& renderer) const {
        return renderer.material[0] || !material ? renderer.material : material;
    }
};
struct Character {
    std::string_view name;
    const Rig& rig;
    std::span<const Part> parts;
};

// One clock, transition and pose per actor. Shared by the preview and the scene system.
struct Playback {
    Controller controller;
    Target initial{};
    bool started{};
    material_storage::List<BodyState,256,true> states;

    template<class Ground = GroundPlane>
    bool advance(const auto& rig, const Animator& settings, float dt, std::span<Pose> pose,
                 const Transform& world = {}, Ground&& ground = Ground{}) {
        Target target{settings.clip,settings.tree};
        float inputs[32]{settings.input0,settings.input1,settings.input2,settings.input3};
        for (unsigned i=4;i<rig.blends.size() && i<32;++i) inputs[i]=rig.blends[i].value;
        if (!started || initial!=target) {
            states.clear();
            controller = {};
            initial = target;
            controller.player.target = initial;
            if (!sample(rig,initial,0,pose,inputs)) return false;
        } else if (!settings.playing) {
            controller.delta={};
            return true;
        }
        started = true;
        controller.player.speed = settings.speed;
        if (settings.playing && !controller.update(rig,dt,pose,inputs)) return false;
        if (rig.feet.empty() && rig.bodies.empty()) return true;
        if (states.size()!=rig.bodies.size() && !material_storage::resize(states,rig.bodies.size())) return false;
        auto frame=Matrix::from(world);
        frame.origin=frame.point(controller.delta);
        return physicalPose(rig,pose,frame,inputs,settings.playing ? dt : 0,
                            {states.data(),states.size()},ground);
    }
    static bool matches(unsigned actor, unsigned group, unsigned object, unsigned link) {
        return link ? link==group : actor==object;
    }
};

namespace actors {
template<class T> Result<T*> require(auto& object) {
    if (auto* component = object.template getComponent<T>()) return component;
    return object.template addComponent<T>();
}

// Mesh preparation is independent of sampling. Replace streams only when the binding changes.
struct Renderer {
    unsigned index{};
    const Part* bound{};
    Status draw(auto& object, const SkinnedMeshRenderer& settings, const Part& part,
                std::span<const Pose> pose, std::span<Matrix> matrices) {
        auto target = require<Drawable>(object);
        if (!target) return fail(target.error());
        auto& geometry = **target;
        VertexAttributes* channels{};
        Material* paint{};
        if constexpr (Skin::hardware()) {
            auto attributes = require<VertexAttributes>(object);
            if (!attributes) return fail(attributes.error());
            channels = *attributes;
        }
        const auto* source=part.materialPath(settings);
        if (Skin::hardware() || *source || object.template getComponent<Material>()) {
            auto material = require<Material>(object);
            if (!material) return fail(material.error());
            paint = *material;
            paint->source = source;
            if constexpr (Skin::hardware()) paint->shader = part.shader;
            if (!material_storage::valid(paint->source)) return fail("Skinned material path too long");
        }
        if (bound != &part || geometry.empty()) {
            bound = nullptr;
            if (!part.skin.prepare(unsigned(pose.size()),geometry,channels))
                return fail("Cannot prepare skinned mesh");
            if constexpr (Skin::hardware()) paint->parameters.clear();
            bound = &part;
        }
        if (!part.skin.apply(pose,matrices,geometry,paint)) return fail("Cannot apply skin palette");
        return {};
    }
};

struct Instance {
    unsigned index{};
    unsigned group{};
    const Character* character{};
    Playback playback;
    material_storage::List<Pose,256,true> joints;
    std::span<Pose> pose() { return {joints.data(),joints.size()}; }

    Status update(std::span<const Character> catalog, const Animator& settings, Transform& transform,
                  float dt, auto&& ground) {
        group = settings.group;
        if (!character || character->name != settings.rig) {
            character = nullptr;
            for (const auto& item : catalog)
                if (item.name == settings.rig) { character = &item; break; }
            if (!character) return fail("Animator rig missing. Check the asset name and rebuild the game");
            if (!material_storage::resize(joints,character->rig.bones.size())) return fail("Animation pose capacity");
            playback = {};
        }
        if (!playback.advance(character->rig,settings,dt,pose(),transform,ground)) return fail("Invalid animation state");
        if (character->rig.motionRoot >= 0)
            transform.position = Matrix::from(transform).point(playback.controller.delta);
        return {};
    }
};
}

// All render passes reuse this pose until the next Animation phase. The largest palette is shared.
template<class Scenes>
class Actors {
    using Storage = typename Scenes::Storage;
    typename Storage::template Indexed<actors::Instance,"Animator"> actors_;
    typename Storage::template Indexed<actors::Renderer,"SkinnedMeshRenderer"> renderers_;
    material_storage::List<Matrix,256,true> matrices_;
    unsigned revision_{};
public:
    Status update(auto& runtime, Scenes& scenes, float dt, std::span<const Character> catalog) {
#if ALPHA_SCENE_ADVANCED_PHYSICS
        // Query only when an authored chain actually needs a surface. Resolve
        // mesh handles in the physics adapter, never retain a borrowed model.
        Status query;
        auto ground = [&](Vec3 p, float distance, float& y) {
            using namespace Physics;
            if (!query) return false;
            SweepContact hit;
            bool any=false;
            p.y+=distance;
            auto probe=Collider3D::sphere(p,.001f);
            query=scenes.template each<MeshCollider3D>(runtime,[&](unsigned,auto& obj,const MeshCollider3D& mesh) {
                any=true;
                return constraints::geometry(obj,runtime.resources(),[&](const CollisionGeometry& surface)->Status {
                    hit.include(surface.cast(probe,{0,-2*distance,0},mesh));
                    return {};
                });
            });
            if (!any) { y=0; return true; }
            if (!hit) return false;
            y=p.y-2*distance*hit.fraction-probe.radius;
            return true;
        };
        auto status=update(runtime,scenes,dt,catalog,ground);
        if (!query) return query;
        return status;
#else
        return update(runtime,scenes,dt,catalog,GroundPlane{});
#endif
    }
    Status update(auto& runtime, Scenes& scenes, float dt, std::span<const Character> catalog, auto&& ground) {
        // The registered pipeline replaces its session on scene changes. Also support direct SDK use.
        if (revision_ != scenes.revision()) {
            revision_ = scenes.revision();
            actors_.eraseIf([](auto&) { return true; });
            renderers_.eraseIf([](auto&) { return true; });
            matrices_ = {};
        }
        for (auto& actor : actors_) actor.group = 0;
        auto result = scenes.template each<Animator>(runtime,[&](unsigned i,auto& obj,const Animator& settings)->Status {
            if (settings.group)
                for (auto& a : actors_) if (a.group == settings.group) return fail("Duplicate Animator group");
            auto* state = actors_.find(i);
            if (!state) {
                if (!actors_.append({.index=i})) return fail("Animator capacity");
                state = &actors_.back();
            }
            return state->update(catalog,settings,obj.transform(),dt,ground);
        });
        if (!result) return result;
        return scenes.template each<SkinnedMeshRenderer>(runtime,
            [&](unsigned i,auto& obj,const SkinnedMeshRenderer& settings)->Status {
                auto* state = actors_.find(i);
                if (settings.group) {
                    state = nullptr;
                    for (auto& a : actors_) if (a.group == settings.group) { state = &a; break; }
                } else if (!obj.template getComponent<Animator>()) state = nullptr;
                if (!settings.visible || !state) {
                    if (renderers_.find(i))
                        if (auto* geometry=obj.template getComponent<Drawable>()) geometry->clear();
                    return {};
                }
                if (settings.part >= state->character->parts.size()) return fail("Invalid skinned mesh part");
                auto& part = state->character->parts[settings.part];
                if (matrices_.size()<part.skin.joints.size() && !material_storage::resize(matrices_,part.skin.joints.size()))
                    return fail("Skin palette capacity");
                auto* renderer = renderers_.find(i);
                if (!renderer) {
                    if (!renderers_.append({.index=i})) return fail("Skinned mesh capacity");
                    renderer = &renderers_.back();
                }
                return renderer->draw(obj,settings,part,state->pose(),{matrices_.data(),matrices_.size()});
            });
    }
};
}
