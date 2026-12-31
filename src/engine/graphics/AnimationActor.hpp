#pragma once
#include <Alpha/Engine/SimulationFeatures.hpp>
#include <Alpha/Engine/Animator.hpp>
#include <Alpha/Engine/SkinnedMeshRenderer.hpp>
#include <Alpha/Engine/AnimationSkin.hpp>
#include <Alpha/Engine/AnimationPhysics.hpp>
#include <Alpha/Engine/Drawable.hpp>
#if ALPHA_HAS_CHARACTER_LOD
#include <Alpha/Engine/CharacterLod.hpp>
#endif
#if ALPHA_HAS_ADAPTIVE_UPDATE
#include <Alpha/Engine/AdaptiveUpdate.hpp>
#endif
#include <type_traits>
#if !ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK || ALPHA_HAS_CHARACTER_LOCOMOTION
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
#if ALPHA_HAS_CHARACTER_LOD
    std::span<const unsigned> remap{},sourceBones{};
#endif
    const char* materialPath(const SkinnedMeshRenderer& renderer) const {
        return renderer.material[0] || !material ? renderer.material : material;
    }
};
struct Character {
    std::string_view name;
    const Rig& rig;
    std::span<const Part> parts;
#if ALPHA_HAS_CHARACTER_LOD
    const Character* reduced{};
    const CharacterAtlas* atlas{};
#endif
};

// Packed games know the entire catalogue, including every reduced rig.
// Dynamic catalogues keep the general solver in Actors by default.
consteval bool needsPhysicalPose(std::span<const Character> catalog) {
    auto physical = [](const Rig& rig) { return !rig.feet.empty() || !rig.bodies.empty(); };
    for (const auto& actor : catalog) {
        if (physical(actor.rig)) return true;
#if ALPHA_HAS_CHARACTER_LOD
        if (actor.reduced && physical(actor.reduced->rig)) return true;
#endif
    }
    return false;
}

// A single prepare pass has one dt and immutable clips. Only cache a looping
// clip whose entire motion is extracted. No actor state or pose is borrowed.
struct StrideSample {
#if ALPHA_HAS_ADAPTIVE_UPDATE
    const Rig* rig{};
    unsigned clip{};
    float time{}, speed{}, dt{}, nextTime{};
    Vec3 delta{};
#endif
};

// One clock, transition and pose per actor. Shared by the preview and the scene system.
struct Playback {
    Controller controller;
    Target initial{};
    bool started{}, sampled{};
    material_storage::List<BodyState,256,true> states;

#if ALPHA_HAS_ADAPTIVE_UPDATE
    bool deferred{};
    float endpoint{};

    // Only a plain clip has no procedural dependencies on the previous pose.
    // Hidden actors retain the last palette. For a visible distant actor,
    // reuse Pose::sample for a predicted endpoint, never across a key, a
    // loop boundary or more than 100 ms. Compose the interpolated pose each
    // tick, so the renderer still sees continuous motion.
    bool reuse(const Rig& rig, const Animator& settings, float dt, std::span<Pose> pose,
               Target target, const AdaptiveUpdate* policy, StrideSample* stride = nullptr) {
        auto& current = controller.player;
        if ((!policy && !endpoint && rig.motionRoot < 0) || !settings.playing || !started || !current.elapsed ||
            !current.playing || target != current.target ||
            target.tree || target.index >= rig.clips.size() || current.elapsed < current.transition ||
            !rig.layers.empty() || !rig.feet.empty() || !rig.bodies.empty() ||
            !rig.transitions.empty() || !(dt > 0) || !std::isfinite(settings.speed)) return false;
        auto retainPose = [&] {
            deferred = policy && !policy->visible;
            sampled = !deferred;
            endpoint = 0;
        };
        if (stride && stride->rig == &rig && stride->clip == target.index &&
            stride->time == current.time && stride->speed == settings.speed && stride->dt == dt) {
            current.time = stride->nextTime;
            current.speed = settings.speed;
            current.elapsed += dt;
            controller.delta = stride->delta;
            retainPose();
            return true;
        }
        const auto& clip = rig.clips[target.index];
        // A clip containing only extracted translation leaves the local
        // skeleton in its bind pose. Only the clock and delta can change.
        const bool invariant = rig.motionRoot >= 0 &&
            std::all_of(clip.tracks.begin(), clip.tracks.end(), [&](const auto& track) {
                return track.bone == unsigned(rig.motionRoot) && track.channel <= Channel::Z;
            });
        if (!policy && !endpoint && !invariant) return false;
        auto next = current;
        next.speed = settings.speed;
        float end{};
        if (!next.advance(rig, dt, &end) || !next.playing) return false;
        Vec3 delta{};
        if (rig.motionRoot >= 0) {
            // Integrate every stride including loop wraps. A nested root
            // requires its parent's current frame and hence a full pose.
            const unsigned joint = unsigned(rig.motionRoot);
            if (joint >= rig.bones.size() || rig.bones[joint].parent >= 0 ||
                !displacement(rig, target, joint, current.time, end, {}, delta))
                return false;
        }
        if (invariant || (policy && !policy->visible)) {
            if (invariant && clip.loop && stride)
                *stride = {&rig,target.index,current.time,settings.speed,dt,next.time,delta};
            retainPose();
        } else {
            if (deferred || next.time <= current.time || !std::isfinite(next.time)) return false;
            if (!policy && (next.time != endpoint || current.speed != settings.speed)) return false;
            if (next.time > endpoint || current.speed != settings.speed) {
                const float span = std::min(.1f, dt * float(policy->interval));
                const float until = current.time + span * settings.speed;
                if (!(until > next.time && until < clip.duration)) return false;
                for (auto& joint : pose) joint.sample = joint.local;
                for (const auto& track : clip.tracks) {
                    if (track.bone >= pose.size() || track.keys.empty()) return false;
                    auto end = std::upper_bound(track.keys.begin(), track.keys.end(), current.time,
                        [](float t, const Key& k) { return t < k.time; });
                    if (end != track.keys.end() && end->time <= until) return false;
                    component(pose[track.bone].sample, track.channel) = evaluate(track.keys, until);
                }
                if (rig.motionRoot >= 0)
                    pose[rig.motionRoot].sample.position = rig.bones[rig.motionRoot].bind.position;
                endpoint = until;
            }
            const float alpha = (next.time - current.time) / (endpoint - current.time);
            for (auto& joint : pose) joint.local = interpolate(joint.local, joint.sample, alpha);
            if (!compose(rig, pose)) return false;
            if (next.time == endpoint) endpoint = 0;
            sampled = true;
        }
        controller.delta = delta;
        current = next;
        return true;
    }
#endif

    // Sampling and integration are separated by the character's collision
    // step. A driven target owns transitions, otherwise the rig graph does.
    template<class Fade = std::integral_constant<int,-1>>
    bool animate(const auto& rig, const Animator& settings, float dt, std::span<Pose> pose,
                 Target target, Fade fade = {}) {
        sampled = false;
        float inputs[32]{settings.input0,settings.input1,settings.input2,settings.input3};
        for (unsigned i=4;i<rig.blends.size() && i<32;++i) inputs[i]=rig.blends[i].value;
#if ALPHA_HAS_ADAPTIVE_UPDATE
        const bool refreshSource = deferred || endpoint > 0;
        endpoint = 0;
        // A pause or a crossfade needs the precise source pose, including
        // time spent offscreen since the last full sample.
        if (refreshSource && (!settings.playing || (fade >= 0 && target != controller.player.target))) {
            if (!sample(rig, controller.player.target, controller.player.time, pose, inputs)) return false;
            if (rig.motionRoot >= 0) {
                if (unsigned(rig.motionRoot) >= rig.bones.size()) return false;
                pose[rig.motionRoot].local.position = rig.bones[rig.motionRoot].bind.position;
                if (!compose(rig, pose)) return false;
            }
        }
        deferred = false;
#endif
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

// Software skinning writes independent drawables. The last stream stays
// available for the rest of this pass while its immutable pose is shared.
struct SkinSample {
    const Part* part{};
    const Pose* pose{};
    const ModelVertex* vertices{};
};

// Mesh preparation is independent of sampling. Replace streams only when the binding changes.
struct Renderer {
    unsigned index{};
    const Part* bound{};
#if ALPHA_HAS_CHARACTER_LOD
    Status sprite(auto& object, const CharacterLod& lod, Vec3 eye, const CharacterAtlas* atlas) {
        auto target = require<Drawable>(object);
        if (!target) return fail(target.error());
        auto material = require<Material>(object);
        if (!material) return fail(material.error());
        auto& geometry = **target;
        auto& paint = **material;
        bound = nullptr;
        paint.source = atlas ? atlas->material : lod.impostorMaterial;
        if (!material_storage::valid(paint.source)) return fail("Impostor material path too long");
        if constexpr (Skin::hardware()) {
            if (auto* channels = object.template getComponent<VertexAttributes>()) channels->clear();
            paint.shader.clear();
            paint.parameters.clear();
        }
        // Keep the four pooled vertices live between frames on PS1.
        if (geometry.vertices.size()!=4 || geometry.indices.size()!=6) {
            geometry.clear();
            if (!material_storage::resize(geometry.vertices,4) || !material_storage::resize(geometry.indices,6))
                return fail("Impostor drawable capacity");
        }
        if (!lod.billboard(object.transform(),eye,{geometry.vertices.data(),4},atlas)) {
            geometry.clear();
            return {};
        }
        std::copy_n(CharacterLod::indices,6,geometry.indices.data());
        return {};
    }
    // Transient CPU geometry replaces the GPU skin only inside the blend band.
    // Clear the binding so the next ordinary draw restores immutable streams.
    Status morph(auto& object, const SkinnedMeshRenderer& settings, const Part& part,
                 std::span<const Pose> pose, std::span<Matrix> matrices, auto blend) {
        auto target=require<Drawable>(object);
        if (!target) return fail(target.error());
        auto& geometry=**target;
        bound=nullptr;
        if constexpr (Skin::hardware())
            if (auto* channels=object.template getComponent<VertexAttributes>()) channels->clear();
        const char* source=part.materialPath(settings);
        if (Skin::hardware() || *source || object.template getComponent<Material>()) {
            auto material=require<Material>(object);
            if (!material) return fail(material.error());
            auto& paint=**material;
            paint.source=source;
            if (!material_storage::valid(paint.source)) return fail("Skinned material path too long");
            if constexpr (Skin::hardware()) {
                paint.shader.clear();
                paint.parameters.clear();
            }
        }
        if (!material_storage::resize(geometry.vertices,part.skin.vertices.size()) ||
            !material_storage::resize(geometry.indices,part.skin.indices.size())) return fail("Character morph capacity");
        std::copy(part.skin.indices.begin(),part.skin.indices.end(),geometry.indices.data());
        std::span<ModelVertex> output(geometry.vertices.data(),geometry.vertices.size());
        if (!part.skin.palette(pose,matrices) || !part.skin.deform<Skin::hardware()>(matrices,output) || !blend(output))
            return fail("Invalid character morph");
        return {};
    }
#endif
    Status draw(auto& object, const SkinnedMeshRenderer& settings, const Part& part,
                std::span<const Pose> pose, std::span<Matrix> matrices, SkinSample& last) {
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
        if constexpr (!Skin::hardware()) {
            if (last.part == &part && last.pose == pose.data() && geometry.vertices.size() == part.skin.vertices.size()) {
                // An aligned vertex copy avoids the byte-wide freestanding memmove.
                for (unsigned i = 0; i < geometry.vertices.size(); ++i)
                    geometry.vertices[i] = last.vertices[i];
                return {};
            }
        }
        if (!part.skin.apply<Skin::hardware()>(pose,matrices,geometry,paint)) return fail("Cannot apply skin palette");
        if constexpr (!Skin::hardware()) last = {&part,pose.data(),geometry.vertices.data()};
        return {};
    }
};

#if ALPHA_HAS_CHARACTER_LOD
struct Instance;
// A bounded, frame-local lookup. A collision only costs another sample.
struct PoseSamples {
    const Instance* slots[16]{};
};
#endif

struct Instance {
    unsigned index{};
    unsigned group{};
    const Character* character{};
    Playback playback;
    material_storage::List<Pose,256,true> joints;
    std::span<Pose> pose() { return {joints.data(),joints.size()}; }

#if ALPHA_HAS_CHARACTER_LOD
    const Character* original{};
    const CharacterLod* policy{};
    float transition{};
    const Instance* shared{};
    bool impostor : 1 {}, drawn : 1 {}, stale : 1 {}, mutablePose : 1 {}, sharePose : 1 {};
    const CharacterAtlas* atlas() const {
        return policy && policy->autoImpostor && !policy->impostorMaterial[0] ? original->atlas : nullptr;
    }

    // A shared sample is read-only. Recreate the private pose at the same
    // playback time before a pause, a transition or a return to the full rig.
    bool ownPose(const Animator& settings) {
        const auto& rig = character->rig;
        if (joints.size()!=rig.bones.size() && !material_storage::resize(joints,rig.bones.size())) return false;
        if (!stale) return true;
        shared = nullptr;
        stale = false;
#if ALPHA_HAS_ADAPTIVE_UPDATE
        playback.deferred = false;
        playback.endpoint = 0;
#endif
        if (!playback.started) return true;
        const float inputs[]{settings.input0,settings.input1,settings.input2,settings.input3};
        auto& player = playback.controller.player;
        if (!sample(rig,player.target,player.time,pose(),inputs)) return false;
        if (rig.motionRoot < 0) return true;
        if (unsigned(rig.motionRoot)>=rig.bones.size()) return false;
        joints[rig.motionRoot].local.position = rig.bones[rig.motionRoot].bind.position;
        return compose(rig,pose());
    }

    // Only a plain clip is a pure function of (rig, target, time). Every
    // instance advances its own clock and integrates its own displacement.
    bool sampleShared(PoseSamples& cache, const Animator& settings, Target target, float dt) {
        const Rig& rig = character->rig;
        auto next = playback.controller.player;
        if (!settings.playing || target.tree || !std::isfinite(settings.speed) ||
            !rig.transitions.empty() || !rig.layers.empty() || !rig.feet.empty() || !rig.bodies.empty() ||
            (playback.started && (next.target != target || next.elapsed < next.transition))) return false;
        next.target = target;
        next.speed = settings.speed;
        Vec3 delta{};
        if (rig.motionRoot >= 0 && next.playing) {
            const unsigned root = unsigned(rig.motionRoot);
            if (root >= rig.bones.size() || rig.bones[root].parent >= 0 ||
                !displacement(rig,target,root,next.time,next.time+dt*next.speed,{},delta)) return false;
        }
        if (!next.advance(rig,dt)) return false;
        shared = nullptr;
        if (!impostor) {
            auto& slot = cache.slots[((std::uintptr_t(character)>>4) ^ target.index) % std::size(cache.slots)];
            if (slot && slot->character == character && slot->playback.controller.player.target == target &&
                slot->playback.controller.player.time == next.time &&
                slot->playback.controller.player.elapsed >= slot->playback.controller.player.transition) {
                // Automatic motor links can retarget on contact in finish().
                // Reuse sampling work but keep writable transforms private.
                if (mutablePose || slot->mutablePose) {
                    if (!material_storage::resize(joints,rig.bones.size())) return false;
                    std::copy_n(slot->joints.data(),joints.size(),joints.data());
                } else shared = slot;
            } else {
                if (!material_storage::resize(joints,rig.bones.size()) || !sample(rig,target,next.time,pose())) return false;
                if (rig.motionRoot >= 0) {
                    joints[rig.motionRoot].local.position = rig.bones[rig.motionRoot].bind.position;
                    if (!compose(rig,pose())) return false;
                }
                slot = this;
            }
        }
        playback.initial = target;
        playback.started = true;
        playback.sampled = !impostor;
        playback.controller = {next,delta};
#if ALPHA_HAS_ADAPTIVE_UPDATE
        playback.deferred = false;
        playback.endpoint = 0;
#endif
        stale = shared || impostor;
        if (stale && !joints.empty()) joints.clear();
        return true;
    }
#endif

    std::span<const Pose> view() const {
#if ALPHA_HAS_CHARACTER_LOD
        if (impostor) return {};
        if (shared) return {shared->joints.data(),shared->joints.size()};
#endif
        return {joints.data(),joints.size()};
    }

    Status bind(std::span<const Character> catalog, const Animator& settings
#if ALPHA_HAS_CHARACTER_LOD
                , const CharacterLod* lod = nullptr, const Transform& placement={}, Vec3 eye={},
                const CharacterLod::Lens& lens={}
#endif
                ) {
        group = settings.group;
#if ALPHA_HAS_CHARACTER_LOD
        auto& base = original;
#else
        auto& base = character;
#endif
        if (!base || base->name != settings.rig) {
            base = nullptr;
            for (const auto& item : catalog)
                if (item.name == settings.rig) { base = &item; break; }
            if (!base) return fail("Animator rig missing. Check the asset name and rebuild the game");
            playback = {};
        }
#if ALPHA_HAS_CHARACTER_LOD
        const auto decision=lod ? lod->choose(placement,eye,lens,base->atlas!=nullptr) : CharacterLod::Decision{};
        policy = decision.level == CharacterLod::Level::Full ? nullptr : lod;
        sharePose = policy && policy->sharePose;
        if constexpr (!Skin::hardware())
            sharePose = lod && lod->enabled && lod->sharePose;
        impostor = decision.level == CharacterLod::Level::Impostor;
        transition=0;
        drawn = false;
        // Keep crossfade source transforms in their own bone order.
        const auto& player = playback.controller.player;
        if (!character || !playback.started || player.elapsed >= player.transition) {
            const auto* choice = policy && base->reduced ? base->reduced : base;
            if (character != choice) stale = true;
            character = choice;
            if (policy || base->reduced) transition=decision.mix;
        }
#else
        if (joints.size()!=character->rig.bones.size() && !material_storage::resize(joints,character->rig.bones.size()))
            return fail("Animation pose capacity");
#endif
        return {};
    }

    Status prepare(Animator& settings, auto& object, float dt
#if ALPHA_HAS_CHARACTER_LOD
                   , PoseSamples* samples = nullptr
#endif
                   , [[maybe_unused]] StrideSample* stride = nullptr
                   ) {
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
#endif
#if ALPHA_HAS_CHARACTER_LOCOMOTION
        auto* control = object.template getComponent<Physics::CharacterLocomotion>();
        const LocomotionBinding locomotion{control};
        locomotion.publish(settings);
#if !ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK
        if (link && link->automatic) target = locomotion.target(rig, target);
#endif
#endif
#if ALPHA_HAS_ADAPTIVE_UPDATE || ALPHA_HAS_CHARACTER_LOD
        bool simple = !released;
#if !ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK
        if (link && (link->ragdoll || !scalar::zero(link->blend))) simple = false;
#endif
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
        if (object.template getComponent<Physics::Ragdoll3D>()) simple = false;
#endif
#endif
        bool ready = false;
#if ALPHA_HAS_CHARACTER_LOD
#if !ALPHA_PS1 || (ALPHA_SCENE_MOTION_LINK && ALPHA_SCENE_CHARACTER_MOTOR)
        mutablePose = motor && link && link->automatic;
#endif
        ready = simple && samples && (impostor || sharePose) && sampleShared(*samples,settings,target,dt);
        if (!ready && !ownPose(settings)) return fail("Cannot restore animation pose");
#endif
#if ALPHA_HAS_ADAPTIVE_UPDATE
        if (!ready && simple) {
            const auto* rate = AdaptiveUpdate::deferred<&AdaptiveUpdate::animation>(object);
            ready = playback.reuse(rig, settings, dt, pose(), target, rate, stride);
        }
#endif
        if (!ready) {
#if !ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK
            if (!playback.animate(rig,settings,dt,pose(),target,fade)) return fail("Invalid animation state");
#else
            if (!playback.animate(rig,settings,dt,pose(),target)) return fail("Invalid animation state");
#endif
        }
        if (released || !dt) return {};
        auto& transform = object.transform();
#if !ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK
        if (link && (link->ragdoll || !scalar::zero(link->blend))) {
#if ALPHA_HAS_CHARACTER_LOCOMOTION
            // Recovery must not replay an old dash or a buffered jump.
            if (control) control->reset();
#endif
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
                // A driven MotionLink measured the same intent above.
                const float limit = dt *
#if !ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK
                    (link ? settings.input0 : motion::horizontal(motor->desiredVelocity));
#else
                    motion::horizontal(motor->desiredVelocity);
#endif
                const float length = motion::horizontal(delta);
                if (length > limit) {
                    const float scale = limit / length;
                    delta.x *= scale;
                    delta.z *= scale;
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

    template<bool Physical = true>
    Status finish(Animator& settings, auto& object, float dt, auto& ground) {
        const auto& rig = character->rig;
#if ALPHA_HAS_CHARACTER_LOCOMOTION
        const LocomotionBinding locomotion{object.template getComponent<Physics::CharacterLocomotion>()};
#endif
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
#if ALPHA_HAS_CHARACTER_LOCOMOTION
                const bool stateChanged = locomotion.changed(settings);
#else
                constexpr bool stateChanged = false;
#endif
                link->select(settings,link->measure(*motor,link->rootMotion && rig.motionRoot>=0));
                // Observe a jump, landing or obstruction on the same step.
                // The motor has already consumed the only root displacement.
                if (settings.playing && link->automatic && (stateChanged || previous != link->state)) {
                    auto selected = link->target(rig,{settings.clip,settings.tree});
#if ALPHA_HAS_CHARACTER_LOCOMOTION
                    locomotion.publish(settings);
                    selected = locomotion.target(rig,selected);
#endif
                    if (previous != link->state || selected != playback.controller.player.target) {
#if ALPHA_HAS_CHARACTER_LOD
                        if (!ownPose(settings)) return fail("Cannot restore motor pose");
#endif
                        if (!playback.animate(rig,settings,0,pose(),selected,link->fade))
                            return fail("Invalid MotionLink target");
                    }
                }
            }
#endif
            blend.bodies = link->weight();
            blend.feet = link->grounded ? 1 - blend.bodies : 0;
        }
#else
        RigWeights blend;
#endif
#if ALPHA_HAS_CHARACTER_LOCOMOTION
        locomotion.publish(settings);
#endif
        if constexpr (!Physical) return {};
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

#if ALPHA_HAS_CHARACTER_LOD
// Both binding and rendering use the same camera sample for this update.
struct LodView {
    Vec3 eye{};
    CharacterLod::Lens lens{};

    bool select(auto& runtime, auto& scenes) {
        if constexpr (requires { runtime.template mayHaveComponent<CharacterLod>(); })
            if (!runtime.template mayHaveComponent<CharacterLod>()) return false;
        if constexpr (requires { scenes.camera(runtime); scenes.object(runtime,0u); }) {
            const int selected = scenes.camera(runtime);
            if (selected >= 0) {
                if (auto* camera = scenes.object(runtime,unsigned(selected))) {
                    eye = camera->transform().position;
                    float fov=60;
                    if constexpr (requires { camera->template getComponent<Camera3D>(); })
                        if (const auto* settings=camera->template getComponent<Camera3D>()) fov=settings->verticalFov;
                    lens=CharacterLod::Lens(camera->transform().rotation,fov);
                    return true;
                }
            }
        }
        return false;
    }

    Status bind(Instance& instance, std::span<const Character> catalog, const Animator& settings,
                auto& obj, bool view) const {
        const CharacterLod* lod = nullptr;
        if constexpr (requires { static_cast<const CharacterLod*>(obj.template getComponent<CharacterLod>()); })
            if (view) lod = obj.template getComponent<CharacterLod>();
#if ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR
        if (lod && obj.template getComponent<Physics::Ragdoll3D>()) lod = nullptr;
#endif
        return instance.bind(catalog,settings,lod,obj.transform(),eye,lens);
    }
};
#endif

// Keep collider queries and support-plane fallback local to the physics adapter.
class SceneGround {
    static bool support(Vec3 p, float& y, Vec3 feet, Vec3 normal, bool mesh = false) {
        if (normal.y > 0) {
            y = feet.y - ((p.x-feet.x)*normal.x + (p.z-feet.z)*normal.z)/normal.y;
            return std::isfinite(y);
        }
        y = 0;
        return !mesh;
    }

  public:
    static Status withGround(auto& runtime, auto& scenes, auto run) {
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
};

class PoseResolver {
#if (ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR) && (!ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK)
    // Fixed bodies track their named bones until release. During recovery
    // they retain their final world pose until the blend reaches zero.
    static Status rigidPose(auto& runtime, auto& scenes, Instance& actor, auto& object, float weight) {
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
  public:
    template<bool Physical>
    static Status resolve(auto& runtime, auto& scenes, Instance& state, Animator& settings,
                          auto& obj, float dt, auto& ground) {
        if (auto s = state.finish<Physical>(settings,obj,dt,ground); !s) return s;
#if (ALPHA_SCENE_RAGDOLLS || ALPHA_EDITOR) && (!ALPHA_PS1 || ALPHA_SCENE_MOTION_LINK)
        if (auto* rig = obj.template getComponent<Physics::Ragdoll3D>(); rig && state.playback.sampled)
            if (auto* link = obj.template getComponent<MotionLink>(); link && (!rig->released || link->blend>0))
                return rigidPose(runtime,scenes,state,obj,link->weight());
#endif
        return {};
    }
};

// Bindings survive between frames. Only the last software skin sample is
// borrowed, within a single draw pass. All meshes reuse one palette buffer.
template<class Storage>
class SkinPass {
    typename Storage::template Indexed<Renderer,"SkinnedMeshRenderer"> renderers_;
    material_storage::List<Matrix,256,true> matrices_;

  public:
    void reset() {
        renderers_.eraseIf([](auto&) { return true; });
        matrices_ = {};
    }

    Status draw(auto& runtime, auto& scenes, auto& instances
#if ALPHA_HAS_CHARACTER_LOD
                , const Vec3& eye
#endif
                ) {
        SkinSample last;
        return scenes.template each<SkinnedMeshRenderer>(runtime,
            [&](unsigned i,auto& obj,const SkinnedMeshRenderer& settings)->Status {
                auto* state = instances.find(i);
                if (settings.group) {
                    state = nullptr;
                    for (auto& a : instances) if (a.group == settings.group) { state = &a; break; }
                } else if (!obj.template getComponent<Animator>()) state = nullptr;
                bool visible = settings.visible && state;
#if ALPHA_HAS_CHARACTER_LOD
                if (state && state->impostor && state->drawn) visible = false;
#endif
                if (!visible) {
                    if (renderers_.find(i))
                        if (auto* geometry=obj.template getComponent<Drawable>()) geometry->clear();
                    return {};
                }
                if (settings.part >= state->character->parts.size()) return fail("Invalid skinned mesh part");
                auto* renderer = renderers_.find(i);
                if (!renderer) {
                    if (!renderers_.append({.index=i})) return fail("Skinned mesh capacity");
                    renderer = &renderers_.back();
                }
#if ALPHA_HAS_CHARACTER_LOD
                if (state->impostor) {
                    state->drawn = true;
                    return renderer->sprite(obj,*state->policy,eye,state->atlas());
                }
#endif
                auto& part = state->character->parts[settings.part];
#if ALPHA_HAS_ADAPTIVE_UPDATE
                if (renderer->bound == &part && state->playback.deferred)
                    if (auto* geometry = obj.template getComponent<Drawable>(); geometry && !geometry->empty()) return {};
#endif
                if (matrices_.size()<part.skin.joints.size() && !material_storage::resize(matrices_,part.skin.joints.size()))
                    return fail("Skin palette capacity");
#if ALPHA_HAS_CHARACTER_LOD
                if (state->transition) {
                    std::span<Matrix> scratch(matrices_.data(),matrices_.size());
                    auto blend=[&](std::span<ModelVertex> vertices) {
                        if (state->policy)
                            return CharacterMorph::flatten(vertices,part.skin,state->character->rig,scratch,
                                *state->policy,state->atlas(),obj.transform(),eye,state->transition);
                        const auto parts=state->original->reduced->parts;
                        if (settings.part>=parts.size()) return false;
                        const auto& low=parts[settings.part];
                        return low.sourceBones.empty() || CharacterMorph::reduce(vertices,low.skin,low.remap,
                            low.sourceBones,state->view(),scratch,state->transition);
                    };
                    return renderer->morph(obj,settings,part,state->view(),scratch,blend);
                }
#endif
                return renderer->draw(obj,settings,part,state->view(),{matrices_.data(),matrices_.size()},last);
            });
    }
};
} // namespace actors

// All render passes reuse this pose until the next Animation phase.
template<class Scenes>
class Actors {
    using Storage = typename Scenes::Storage;
    typename Storage::template Indexed<actors::Instance,"Animator"> actors_;
    actors::SkinPass<Storage> skins_;
    unsigned revision_{};
#if ALPHA_HAS_CHARACTER_LOD
    actors::PoseSamples samples_;
    actors::LodView lod_;
#endif

    Status visitActors(auto& runtime, Scenes& scenes, std::span<const Character> catalog, auto visit) {
        // The registered pipeline replaces its session on scene changes. Also support direct SDK use.
        if (revision_ != scenes.revision()) {
            revision_ = scenes.revision();
            actors_.eraseIf([](auto&) { return true; });
            skins_.reset();
        }
        for (auto& actor : actors_) actor.group = 0;
#if ALPHA_HAS_CHARACTER_LOD
        samples_ = {};
        const bool view = lod_.select(runtime,scenes);
#endif
        return scenes.template each<Animator>(runtime,[&](unsigned i,auto& obj,Animator& settings)->Status {
            if (settings.group)
                for (auto& a : actors_) if (a.group == settings.group) return fail("Duplicate Animator group");
            auto* state = actors_.find(i);
            if (!state) {
                if (!actors_.append({.index=i})) return fail("Animator capacity");
                state = &actors_.back();
            }
#if ALPHA_HAS_CHARACTER_LOD
            if (auto s = lod_.bind(*state,catalog,settings,obj,view); !s) return s;
#else
            if (auto s = state->bind(catalog,settings); !s) return s;
#endif
            return visit(*state,settings,obj);
        });
    }

    Status advance(actors::Instance& state, Animator& settings, auto& obj, float dt, StrideSample& stride) {
#if ALPHA_HAS_CHARACTER_LOD
        return state.prepare(settings,obj,dt,&samples_,&stride);
#else
        return state.prepare(settings,obj,dt,&stride);
#endif
    }

    Status draw(auto& runtime, Scenes& scenes) {
#if ALPHA_HAS_CHARACTER_LOD
        return skins_.draw(runtime,scenes,actors_,lod_.eye);
#else
        return skins_.draw(runtime,scenes,actors_);
#endif
    }

public:
    // Scene index, not group. Use the active rig's bone order with this
    // pose until the next update. Sprite impostors expose no joints.
    const Rig* rig(unsigned index) const {
        const auto* state = actors_.find(index);
        if (!state || !state->character || state->view().empty()) return nullptr;
        return &state->character->rig;
    }
    std::span<const Pose> pose(unsigned index) const {
        const auto* state = actors_.find(index);
        if (!state) return {};
        return state->view();
    }

    // For a motor-driven scene, run the motor once between these two calls.
    Status prepare(auto& runtime, Scenes& scenes, float dt, std::span<const Character> catalog) {
        StrideSample stride;
        return visitActors(runtime,scenes,catalog,[&](auto& state,auto& settings,auto& obj) {
            return advance(state,settings,obj,dt,stride);
        });
    }
    template<bool Physical = true>
    Status finish(auto& runtime, Scenes& scenes, float dt, auto&& ground) {
        if (revision_ != scenes.revision()) return fail("Scene changed during animation");
        auto result = scenes.template each<Animator>(runtime,[&](unsigned i,auto& obj,Animator& settings)->Status {
            auto* state = actors_.find(i);
            if (!state || !state->character) return fail("Animator was not prepared");
            return actors::PoseResolver::resolve<Physical>(runtime,scenes,*state,settings,obj,dt,ground);
        });
        if (!result) return result;
        return draw(runtime,scenes);
    }
    template<bool Physical = true>
    Status finish(auto& runtime, Scenes& scenes, float dt) {
        return actors::SceneGround::withGround(runtime,scenes,[&](auto& ground) {
            return finish<Physical>(runtime,scenes,dt,ground);
        });
    }

    // The one-pass path also serves scenes that have no character motors.
    template<bool Physical = true>
    Status update(auto& runtime, Scenes& scenes, float dt, std::span<const Character> catalog, auto&& ground) {
        [[maybe_unused]] StrideSample stride;
        auto result = visitActors(runtime,scenes,catalog,[&](auto& state,auto& settings,auto& obj) -> Status {
#if ALPHA_PS1 && !ALPHA_SCENE_MOTION_LINK && !ALPHA_SCENE_CHARACTER_MOTOR && !ALPHA_SCENE_NPCS && !ALPHA_SCENE_RAGDOLLS && !ALPHA_SCENE_ADAPTIVE_UPDATE && !ALPHA_HAS_CHARACTER_LOD
            const auto& rig = state.character->rig;
            auto& transform = obj.transform();
            if (!(Physical ? state.playback.advance(rig,settings,dt,state.pose(),transform,ground)
                           : state.playback.animate(rig,settings,dt,state.pose(),{settings.clip,settings.tree})))
                return fail("Invalid animation state");
            if (rig.motionRoot >= 0)
                transform.position = Matrix::from(transform).point(state.playback.controller.delta);
            return {};
#else
            if (auto s = advance(state,settings,obj,dt,stride); !s) return s;
            return actors::PoseResolver::resolve<Physical>(runtime,scenes,state,settings,obj,dt,ground);
#endif
        });
        if (!result) return result;
        return draw(runtime,scenes);
    }
    template<bool Physical = true>
    Status update(auto& runtime, Scenes& scenes, float dt, std::span<const Character> catalog) {
        return actors::SceneGround::withGround(runtime,scenes,[&](auto& ground) {
            return update<Physical>(runtime,scenes,dt,catalog,ground);
        });
    }
};
}
