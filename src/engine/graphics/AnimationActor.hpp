#pragma once
#include <Alpha/Engine/Animator.hpp>
#include <Alpha/Engine/SkinnedMeshRenderer.hpp>
#include <Alpha/Engine/AnimationSkin.hpp>
#include <Alpha/Engine/AnimationPhysics.hpp>
#include <Alpha/Engine/Drawable.hpp>
#include <type_traits>
#if !ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK
#include <Alpha/Engine/AnimationMotionLink.hpp>
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
#include <Alpha/Engine/CharacterMotor.hpp>
#endif
#if ALPHA_SCENE_NPCS || ALPHA_EDITOR
#include <Alpha/Engine/NpcComponents.hpp>
#endif
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
#include <Alpha/Engine/PhysicsEffects.hpp>
#endif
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
    bool started{}, sampled{};
    material_storage::List<BodyState,256,true> states;

    // Sampling and integration are separated by the character's collision
    // step. A driven target owns transitions, otherwise the rig graph does.
    template<class Fade = std::integral_constant<int,-1>>
    bool animate(const auto& rig, const Animator& settings, float dt, std::span<Pose> pose,
                 Target target, Fade fade = {}) {
        sampled = false;
        float inputs[32]{settings.input0,settings.input1,settings.input2,settings.input3};
        for (unsigned i=4;i<rig.blends.size() && i<32;++i) inputs[i]=rig.blends[i].value;
        if (!started || (fade < 0 && initial!=target)) {
            states.clear();
            controller = {};
            initial = target;
            controller.player.target = initial;
            if (!sample(rig,initial,0,pose,inputs)) return false;
        } else if (!settings.playing) {
            controller.delta={};
            return true;
        } else if (fade >= 0 && target!=controller.player.target) {
            initial = target;
            controller.player.play(target,pose,fade);
        }
        started = true;
        controller.player.speed = settings.speed;
        if (settings.playing) {
            if (fade < 0) {
                if (!controller.update(rig,dt,pose,inputs)) return false;
            } else if (!controller.update<false>(rig,dt,pose,inputs)) return false;
        }
        sampled = true;
        return true;
    }

    template<class Blend = RigWeights>
    bool settle(const auto& rig, const Animator& settings, float dt, std::span<Pose> pose,
                const Matrix& frame, auto& ground, Blend blend = {}) {
        if (!sampled || (rig.feet.empty() && rig.bodies.empty())) return true;
        if (states.size()!=rig.bodies.size() && !material_storage::resize(states,rig.bodies.size())) return false;
        const float inputs[]{settings.input0,settings.input1,settings.input2,settings.input3};
        return physicalPose(rig,pose,frame,inputs,settings.playing ? dt : 0,
                            {states.data(),states.size()},ground,blend);
    }

    template<class Ground = GroundPlane>
    bool advance(const auto& rig, const Animator& settings, float dt, std::span<Pose> pose,
                 const Transform& world = {}, Ground&& ground = Ground{}) {
        if (!animate(rig,settings,dt,pose,{settings.clip,settings.tree})) return false;
        if (rig.feet.empty() && rig.bodies.empty()) return true;
        auto frame=Matrix::from(world);
        frame.origin=frame.point(controller.delta);
        return settle(rig,settings,dt,pose,frame,ground);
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

    Status bind(std::span<const Character> catalog, const Animator& settings) {
        group = settings.group;
        if (!character || character->name != settings.rig) {
            character = nullptr;
            for (const auto& item : catalog)
                if (item.name == settings.rig) { character = &item; break; }
            if (!character) return fail("Animator rig missing. Check the asset name and rebuild the game");
            if (!material_storage::resize(joints,character->rig.bones.size())) return fail("Animation pose capacity");
            playback = {};
        }
        return {};
    }

    Status prepare(Animator& settings, auto& object, float dt) {
        if (!(dt >= 0 && std::isfinite(dt))) return fail("Invalid animation time step");
        const auto& rig = character->rig;
        Target target{settings.clip,settings.tree};
        bool root = rig.motionRoot >= 0 && settings.playing;
        bool released = false;
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
        if (const auto* ragdoll = object.template getComponent<Physics::Ragdoll3D>()) released = ragdoll->released;
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
        auto* motor = object.template getComponent<Physics::CharacterMotor>();
#endif
#if ALPHA_SCENE_NPCS || ALPHA_EDITOR
        const auto* npc = object.template getComponent<AI::Npc>();
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK
        float fade = -1;
        auto* link = object.template getComponent<MotionLink>();
        if (link) {
            root &= link->rootMotion;
#if ALPHA_SCENE_NPCS || ALPHA_EDITOR
            if (npc) {
                link->velocity = npc->velocity;
                link->grounded = true;
            }
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
            const float pace = motor ? link->measure(*motor,root) : link->speed();
#else
            const float pace = link->speed();
#endif
            if (!link->valid() || !std::isfinite(pace)) return fail("Invalid MotionLink");
            if (settings.playing) link->advance(dt,released);
            link->select(settings,pace);
            if (link->automatic) {
                target = link->target(rig,target);
                fade = link->fade;
            }
        }
        if (!playback.animate(rig,settings,dt,pose(),target,fade)) return fail("Invalid animation state");
#else
        if (!playback.animate(rig,settings,dt,pose(),target)) return fail("Invalid animation state");
#endif
        if (released || !dt) return {};
        auto& transform = object.transform();
#if !ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK
        if (link && (link->ragdoll || link->blend > 0)) {
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
            if (motor) {
                motor->jumpRequested = false;
                motor->addRootMotion({});
            }
#endif
            return {};
        }
#endif
        if (!root) return {};
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
        if (motor) {
            auto delta = Matrix::from(transform).direction(playback.controller.delta);
#if ALPHA_SCENE_NPCS || ALPHA_EDITOR
            // Steering may shorten a stride at a waypoint or to yield to
            // another NPC. A longer authored step must respect that limit.
            if (npc) {
                const auto v = motor->desiredVelocity;
                const float limit = dt * std::sqrt(v.x*v.x + v.z*v.z);
                const float length = std::sqrt(delta.x*delta.x + delta.z*delta.z);
                if (length > limit) {
                    delta.x *= limit / length;
                    delta.z *= limit / length;
                }
            }
#endif
            motor->addRootMotion(delta);
            return {};
        }
#endif
#if ALPHA_SCENE_NPCS || ALPHA_EDITOR
        if (npc) return {}; // Navigation already applied this step without a motor.
#endif
        transform.position = Matrix::from(transform).point(playback.controller.delta);
        return {};
    }

    Status finish(Animator& settings, auto& object, float dt, auto& ground) {
        const auto& rig = character->rig;
#if !ALPHA_PS1 || (ALPHA_SCENE_MOTION_LINK && ALPHA_SCENE_CHARACTER_MOTOR)
        const auto* motor = object.template getComponent<Physics::CharacterMotor>();
#endif
#if !ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK
        PhysicalBlend blend;
        if (auto* link = object.template getComponent<MotionLink>()) {
            blend.velocity = link->velocity;
#if !ALPHA_PS1 || ALPHA_SCENE_CHARACTER_MOTOR
            if (motor && motor->initialized) {
                const auto previous = link->state;
                link->select(settings,link->measure(*motor,link->rootMotion && rig.motionRoot>=0));
                // Observe a jump, landing or obstruction on the same step.
                // The motor has already consumed the only root displacement.
                if (settings.playing && link->automatic && previous != link->state &&
                    !playback.animate(rig,settings,0,pose(),link->target(rig,{settings.clip,settings.tree}),link->fade))
                    return fail("Invalid MotionLink target");
            }
#endif
            blend.bodies = link->weight();
            blend.feet = link->grounded ? 1 - blend.bodies : 0;
        }
#else
        RigWeights blend;
#endif
        if (rig.feet.empty() && rig.bodies.empty()) return {};
        const auto frame = Matrix::from(object.transform());
        auto probe = [&](Vec3 p, float reach, float& y) {
#if !ALPHA_PS1 || (ALPHA_SCENE_MOTION_LINK && ALPHA_SCENE_CHARACTER_MOTOR)
            // The scene probe can fall back to the current support plane
            // on primitive platforms. Explicit three-argument probes own it.
            if constexpr (requires { ground(p,reach,y,frame.origin,motor->groundNormal); })
                if (motor && motor->grounded)
                    return ground(p,reach,y,frame.origin,motor->groundNormal);
#endif
            return ground(p,reach,y);
        };
        if (!playback.settle(rig,settings,dt,pose(),frame,probe,blend))
            return fail("Invalid physical animation");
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

    static bool support(Vec3 p, float& y, Vec3 feet, Vec3 normal, bool mesh = false) {
        if (normal.y > 0) {
            y = feet.y - ((p.x-feet.x)*normal.x + (p.z-feet.z)*normal.z)/normal.y;
            return std::isfinite(y);
        }
        y = 0;
        return !mesh;
    }

    Status withGround(auto& runtime, Scenes& scenes, auto run) {
#if ALPHA_SCENE_ADVANCED_PHYSICS
        // Query only when an authored chain actually needs a surface. Resolve
        // mesh handles in the physics adapter, never retain a borrowed model.
        Status query;
        auto ground = [&](Vec3 p, float distance, float& y, Vec3 feet = {}, Vec3 normal = {}) {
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
            if (!hit) return support(p,y,feet,normal,any);
            y=p.y-2*distance*hit.fraction-probe.radius;
            return true;
        };
        auto status=run(ground);
        if (!query) return query;
        return status;
#elif !ALPHA_PS1 || (ALPHA_SCENE_MOTION_LINK && ALPHA_SCENE_CHARACTER_MOTOR)
        auto ground = [](Vec3 p, float, float& y, Vec3 feet = {}, Vec3 normal = {}) {
            return support(p,y,feet,normal);
        };
        return run(ground);
#else
        GroundPlane ground;
        return run(ground);
#endif
    }

    Status visitActors(auto& runtime, Scenes& scenes, std::span<const Character> catalog, auto visit) {
        // The registered pipeline replaces its session on scene changes. Also support direct SDK use.
        if (revision_ != scenes.revision()) {
            revision_ = scenes.revision();
            actors_.eraseIf([](auto&) { return true; });
            renderers_.eraseIf([](auto&) { return true; });
            matrices_ = {};
        }
        for (auto& actor : actors_) actor.group = 0;
        return scenes.template each<Animator>(runtime,[&](unsigned i,auto& obj,Animator& settings)->Status {
            if (settings.group)
                for (auto& a : actors_) if (a.group == settings.group) return fail("Duplicate Animator group");
            auto* state = actors_.find(i);
            if (!state) {
                if (!actors_.append({.index=i})) return fail("Animator capacity");
                state = &actors_.back();
            }
            if (auto s = state->bind(catalog,settings); !s) return s;
            return visit(*state,settings,obj);
        });
    }

#if (ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR) && (!ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK)
    // Fixed bodies track their named bones until release. During recovery
    // they retain their final world pose until the blend reaches zero.
    Status rigidPose(auto& runtime, Scenes& scenes, actors::Instance& actor, auto& object, float weight) {
        unsigned owner{};
        if constexpr (requires { scenes.sourceId(actor.index); }) owner = scenes.sourceId(actor.index);
        if (!owner) owner = unsigned(object.id());
        const auto& rig = actor.character->rig;
        dynamics::RagdollPose pose(actor.pose(),object.transform(),weight);
        auto status = scenes.template each<Physics::RagdollBone3D>(runtime,
            [&](unsigned,auto& body,const Physics::RagdollBone3D& bone) -> Status {
                if (bone.root != owner) return {};
                const auto& name = body.name();
                const int index = rig.bone({name.data(),name.size()});
                if (index < 0) return {};
                if (!pose.map(index,body.transform(),{bone.joint.anchorX,bone.joint.anchorY,bone.joint.anchorZ}))
                    return fail("Duplicate ragdoll bone name");
                return {};
            });
        if (status) pose.apply(rig);
        return status;
    }
#endif
    Status resolve(auto& runtime, Scenes& scenes, actors::Instance& state, Animator& settings,
                   auto& obj, float dt, auto& ground) {
        if (auto s = state.finish(settings,obj,dt,ground); !s) return s;
#if (ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR) && (!ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK)
        if (auto* rig = obj.template getComponent<Physics::Ragdoll3D>(); rig && state.playback.sampled)
            if (auto* link = obj.template getComponent<MotionLink>(); link && (!rig->released || link->blend>0))
                return rigidPose(runtime,scenes,state,obj,link->weight());
#endif
        return {};
    }

    Status draw(auto& runtime, Scenes& scenes) {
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

public:
    // Scene index, not group. The view is valid until the next update.
    std::span<const Pose> pose(unsigned index) const {
        const auto* state = actors_.find(index);
        if (!state) return {};
        return {state->joints.data(),state->joints.size()};
    }

    // For a motor-driven scene, run the motor once between these two calls.
    Status prepare(auto& runtime, Scenes& scenes, float dt, std::span<const Character> catalog) {
        return visitActors(runtime,scenes,catalog,[&](auto& state,auto& settings,auto& obj) {
            return state.prepare(settings,obj,dt);
        });
    }
    Status finish(auto& runtime, Scenes& scenes, float dt, auto&& ground) {
        if (revision_ != scenes.revision()) return fail("Scene changed during animation");
        auto result = scenes.template each<Animator>(runtime,[&](unsigned i,auto& obj,Animator& settings)->Status {
            auto* state = actors_.find(i);
            if (!state || !state->character) return fail("Animator was not prepared");
            return resolve(runtime,scenes,*state,settings,obj,dt,ground);
        });
        if (!result) return result;
        return draw(runtime,scenes);
    }
    Status finish(auto& runtime, Scenes& scenes, float dt) {
        return withGround(runtime,scenes,[&](auto& ground) { return finish(runtime,scenes,dt,ground); });
    }

    // The one-pass path also serves scenes that have no character motors.
    Status update(auto& runtime, Scenes& scenes, float dt, std::span<const Character> catalog, auto&& ground) {
        auto result = visitActors(runtime,scenes,catalog,[&](auto& state,auto& settings,auto& obj) -> Status {
#if ALPHA_PS1 && !ALPHA_SCENE_MOTION_LINK && !ALPHA_SCENE_CHARACTER_MOTOR && !ALPHA_SCENE_NPCS && !ALPHA_SCENE_RAGDOLLS
            const auto& rig = state.character->rig;
            auto& transform = obj.transform();
            if (!state.playback.advance(rig,settings,dt,state.pose(),transform,ground))
                return fail("Invalid animation state");
            if (rig.motionRoot >= 0)
                transform.position = Matrix::from(transform).point(state.playback.controller.delta);
            return {};
#else
            if (auto s = state.prepare(settings,obj,dt); !s) return s;
            return resolve(runtime,scenes,state,settings,obj,dt,ground);
#endif
        });
        if (!result) return result;
        return draw(runtime,scenes);
    }
    Status update(auto& runtime, Scenes& scenes, float dt, std::span<const Character> catalog) {
        return withGround(runtime,scenes,[&](auto& ground) { return update(runtime,scenes,dt,catalog,ground); });
    }
};
}
