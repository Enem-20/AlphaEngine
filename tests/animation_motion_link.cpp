#include "Check.hpp"
#include <Alpha/Engine/AnimationActor.hpp>
#include <Alpha/Engine/SceneStorage.hpp>
#include <limits>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Animation;
using namespace Alpha::Engine::Physics;

namespace {
bool near(float a, float b, float epsilon = .001f) { return std::abs(a-b) < epsilon; }

constexpr Rig::Bone bones[]{{"Root",-1,{{0,1,0}}},{"Arm",0,{{1,0,0}}}};
constexpr Key stride[]{{0,0,Curve::Linear},{1,2}}, sprint[]{{0,0,Curve::Linear},{1,4}};
constexpr Key walking[]{{0,40}}, running[]{{0,80}}, jumping[]{{0,-40}};
constexpr Rig::Track walk[]{{0,Channel::X,stride},{1,Channel::Roll,walking}};
constexpr Rig::Track run[]{{0,Channel::X,sprint},{1,Channel::Roll,running}};
constexpr Rig::Track jump[]{{1,Channel::Roll,jumping}};
constexpr Rig::Clip clips[]{{"Idle",1,true,{}},{"walk",1,true,walk},{"Run",1,true,run},{"Jump",1,false,jump}};

struct Object {
    Transform transform_{};
    Animator animator{"Hero"};
    MotionLink link;
    CharacterMotor* motor{};
#if ALPHA_HAS_CHARACTER_LOCOMOTION
    CharacterLocomotion* control{};
#endif
    AI::Npc* npc{};
    Ragdoll3D* ragdoll{};
    std::string_view name() const { return "Arm"; }
    unsigned id() const { return 5; }
    Transform& transform() { return transform_; }
    template<class T> T* getComponent() {
        if constexpr (std::is_same_v<T,MotionLink>) return &link;
        if constexpr (std::is_same_v<T,CharacterMotor>) return motor;
#if ALPHA_HAS_CHARACTER_LOCOMOTION
        if constexpr (std::is_same_v<T,CharacterLocomotion>) return control;
#endif
        if constexpr (std::is_same_v<T,AI::Npc>) return npc;
        if constexpr (std::is_same_v<T,Ragdoll3D>) return ragdoll;
        return nullptr;
    }
};

struct Scene {
#if ALPHA_PS1
    using Storage = Levels::SceneStorage<[](std::string_view) { return 1u; }>;
#else
    using Storage = Levels::SceneStorage;
#endif
    Object actor, arm;
    RagdollBone3D bone{.root=12,.joint={.kind=Joint3D::Hinge,.connected=12,.anchorX=-.5f}};
    unsigned revision() const { return 1; }
    unsigned sourceId(unsigned) const { return 12; }
    template<class T> Status each(auto&, auto visit) {
        if constexpr (std::is_same_v<T,Animator>) return visit(0,actor,actor.animator);
        if constexpr (std::is_same_v<T,RagdollBone3D>) return visit(1,arm,bone);
        return {};
    }
};

struct Fixture {
    Rig rig{.spatial=true,.bones=bones,.clips=clips,.motionRoot=0};
    Character catalog[1]{{"Hero",rig,{}}};
    Scene scene;
    Actors<Scene> actors;
    int runtime{};
    Object& object() { return scene.actor; }
    float angle() const { return actors.pose(0)[1].local.rotation.z; }
    float height() const { return actors.pose(0)[0].world.origin.y; }
    Status update(float dt=.05f) { return actors.update(runtime,scene,dt,catalog,GroundPlane{}); }
};

void strides() {
    constexpr Key linear[]{{0,3,Curve::Linear},{2,-1}};
    const Rig::Track single[]{{0,Channel::Z,linear}};
    const Rig::Track extended[]{{0,Channel::Z,linear},{1,Channel::Roll,walking}};
    const Rig::Clip strides[]{{"Short",2,true,single},{"Extended",2,true,extended},{"Stop",2,false,single}};
    const Rig rig{.bones=bones,.clips=strides,.motionRoot=0};
    for (float speed : {1.f,-1.f,0.f,2.5f}) {
        Player player{.time=.5f,.speed=speed};
        float end{};
        CHECK(player.advance(rig,5,&end));
        CHECK(end==.5f+5*speed && player.time>=0 && player.time<2);
        Vec3 fast,full{};
        CHECK(displacement(rig,{0},0,.5f,end,{},fast));
        CHECK(displacement(rig,{1},0,.5f,end,{},full));
        CHECK(fast.x==0 && fast.y==0 && fast.z==-10*speed && fast.z==full.z);
    }
    Vec3 stopped{};
    CHECK(displacement(rig,{2},0,1,7,{},stopped) && stopped.z==-2);
}

void states() {
    CHECK(MotionLink::finiteSpeed({1,-2,3}));
    CHECK(!MotionLink::finiteSpeed({0x1p64f,0,0}));
    CHECK(!MotionLink::finiteSpeed({0,0,std::numeric_limits<float>::quiet_NaN()}));
    CHECK(MotionLink::horizontal({-1,0,4.4e-8f})==1);
    CHECK(MotionLink::horizontal({3,0,-4})==5);
    Fixture f;
    auto& link = f.object().link;
    link.rootMotion = false;
    link.fade = .1f;
    CHECK(f.update());
    CHECK(near(f.angle(),0));
    link.velocity = {1,0,0};
    CHECK(f.update() && link.state == MotionLink::State::Walk && near(f.angle(),20));
    CHECK(f.update() && near(f.angle(),40));
    link.velocity = {0,0,3};
    CHECK(f.update() && link.state == MotionLink::State::Run && near(f.angle(),60));
    link.velocity.z = 2.4f;
    CHECK(f.update() && link.state == MotionLink::State::Run && near(f.angle(),80));
    link.grounded = false;
    link.velocity.y = -3;
    CHECK(f.update() && link.state == MotionLink::State::Jump && near(f.angle(),20));
    CHECK(f.object().animator.input1 == 0 && f.object().animator.input2 == -3);
    link.grounded = true;
    link.velocity = {};
    CHECK(f.update() && link.state == MotionLink::State::Idle && near(f.angle(),10));
    CHECK(f.update() && near(f.angle(),0) && near(f.object().transform().position.x,0));
    link.idle = 2;
    CHECK(f.update(.1f) && near(f.angle(),80));
    link.idle = 20;
    CHECK_ERROR(f.update());
    link.runSpeed = -1;
    CHECK(!link.valid());
}

void navigation() {
    Fixture f;
    AI::Npc npc{.velocity={1,0,0}};
    f.object().npc = &npc;
    f.object().transform().position = {3,0,1};
    CHECK(f.update() && near(f.angle(),40));
    CHECK(near(f.object().transform().position.x,3));
    npc.velocity = {0,0,4};
    CHECK(f.update(.2f) && near(f.angle(),80));
    CHECK(near(f.object().animator.input0,4));
    CHECK(near(f.object().transform().position.x,3));
    CharacterMotor motor;
    f.object().motor = &motor;
    motor.desiredVelocity = {.5f,0,0};
    CHECK(f.actors.prepare(f.runtime,f.scene,.1f,f.catalog));
    CHECK(near(motor.rootMotion.x,.05f));
    CHECK(near(f.object().transform().position.x,3));
}

void graph() {
    Fixture f;
    auto& object = f.object();
    const Transition edges[]{{{0},{1},Trigger::Above,0,.5f,0},{{1},{3},Trigger::Below,1,.5f,0}};
    f.rig.transitions = edges;
    object.link.automatic = false;
    object.link.velocity.x = 1;
    object.animator.speed = 2;
    CHECK(f.update(.75f) && near(f.angle(),40));
    CHECK(near(object.transform().position.x,3));
    object.animator.playing = false;
    object.link.grounded = false;
    CHECK(f.update(.2f) && near(f.angle(),40));
    CHECK(near(object.transform().position.x,3));
    object.animator.playing = true;
    CHECK(f.update(.1f) && near(f.angle(),-40));
    CHECK(near(object.transform().position.x,3));
    object.link.ragdoll = true;
    CHECK_ERROR(f.update(-1));
    CHECK(!object.link.blend);
}

#if ALPHA_HAS_CHARACTER_LOCOMOTION
void locomotion() {
    using State = CharacterLocomotion::State;
    constexpr Rig::Clip actions[]{{"Idle",1,true,{}},{"Dash",1,true,run},{"DoubleJump",1,false,jump}};
    CharacterMotor motor{.initialized=true,.grounded=true};
    CharacterLocomotion control;
    Fixture f;
    f.rig.clips = actions;
    f.rig.motionRoot = -1;
    auto& object = f.object();
    object.link.fade = 0;
    object.motor = &motor;
    object.control = &control;
    CHECK(f.actors.prepare(f.runtime,f.scene,.05f,f.catalog));
    control.motion.state = State::Dash;
    CHECK(f.actors.finish(f.runtime,f.scene,.05f));
    CHECK(near(f.angle(),80) && object.animator.input3 == float(State::Dash));
    control.motion.state = State::DoubleJump;
    CHECK(f.update() && near(f.angle(),-40));
    control.motion.state = State::Slide;
    CHECK(f.update() && near(f.angle(),0)); // no Slide in this rig
    object.link.automatic = false;
    const Transition edges[]{{{0},{2},Trigger::Above,3,6.5f,0}};
    f.rig.transitions = edges;
    control.motion.state = State::Dash;
    CHECK(f.update() && near(f.angle(),-40));
    control.publishState = false;
    CHECK(f.update() && object.animator.input3 == object.link.weight());
    object.link.ragdoll = true;
    control.dash();
    control.motion.buffered = .05f;
    CHECK(f.update() && !control.motion.dashRequested && !control.motion.buffered);
}
#endif

void motor() {
    Fixture f;
    CharacterMotor motor;
    f.object().motor = &motor;
    auto& transform = f.object().transform();
    transform.rotation.y = 90;
    transform.scale.x = 2;
    auto& link = f.object().link;
    link.fade = 0;
    Collider3D shapes[]{Collider3D::box({0,-1,0},{20,1,20},2),
                        Collider3D::box({0,1,-1.5f},{1,1,.1f},3)};
    const Queries3D world(shapes);
    motor.desiredVelocity = {1,0,0};
    CHECK(f.actors.prepare(f.runtime,f.scene,.1f,f.catalog));
    CHECK(motor.hasRootMotion && near(motor.rootMotion.z,-.4f));
    CHECK(near(transform.position.z,0));
    CHECK(motor.step(world,transform.position,.1f));
    CHECK(f.actors.finish(f.runtime,f.scene,.1f));
    CHECK(near(transform.position.z,-.4f) && near(transform.position.x,0));
    CHECK(near(f.actors.pose(0)[0].local.position.x,0));
    CHECK(link.grounded && near(link.speed(),4) && link.state == MotionLink::State::Walk);
    CHECK(!motor.hasRootMotion);
    // A blocked stride is discarded. Foot probes see the actual endpoint.
    motor.desiredVelocity = {4,0,0};
    const Foot foot[]{{0,1,.5f}};
    f.rig.feet = foot;
    float probe{};
    auto floor = [&](Vec3 p,float,float&) { probe=p.z; return false; };
    CHECK(f.actors.prepare(f.runtime,f.scene,.1f,f.catalog));
    CHECK(motor.step(world,transform.position,.1f) && motor.hitWall);
    CHECK(f.actors.finish(f.runtime,f.scene,.1f,floor));
    CHECK(near(transform.position.z,-1.049f,.003f) && near(probe,transform.position.z-2));
    // In-place mode uses measured velocity, with same-tick jump and landing.
    link.rootMotion = false;
    motor.desiredVelocity = {};
    motor.jumpRequested = true;
    auto tick = [&] {
        CHECK(f.actors.prepare(f.runtime,f.scene,.05f,f.catalog));
        CHECK(!motor.hasRootMotion);
        CHECK(motor.step(world,transform.position,.05f));
        CHECK(f.actors.finish(f.runtime,f.scene,.05f,floor));
    };
    probe = 0;
    tick();
    CHECK(!link.grounded && link.state == MotionLink::State::Jump && near(f.angle(),-40));
    CHECK(probe == 0);
    for (int i=0; i<30 && !link.grounded; ++i) tick();
    CHECK(link.grounded && link.state == MotionLink::State::Idle && near(f.angle(),0));
}

void physicalBones() {
    Fixture f;
    Body body[]{{0,1,0,0,.1f}};
    f.rig.bodies = body;
    auto& link = f.object().link;
    link.ragdollFade = .2f;
    CHECK(f.update() && near(f.height(),1));
    link.ragdoll = true;
    link.velocity.x = 1;
    CHECK(f.update() && f.height()<1);
    CHECK(f.update() && near(link.weight(),.5f));
    CHECK(f.actors.pose(0)[0].world.origin.x > 0);
    link.velocity = {};
    for (int i=0; i<20; ++i) CHECK(f.update());
    CHECK(near(f.height(),.1f) && near(link.weight(),1));
    link.ragdoll = false;
    CHECK(f.update() && f.height()>.1f && f.height()<1);
    CHECK(f.update() && near(f.height(),.55f));
    link.ragdoll = true;
    CHECK(f.update() && link.weight()>.5f);
    link.ragdoll = false;
    for (int i=0; i<4; ++i) CHECK(f.update());
    CHECK(near(f.height(),1) && near(link.weight(),0));
    CHECK(near(f.object().transform().position.x,0));
}

void platform() {
    Fixture f;
    Body body[]{{0,1,0,0,.1f}};
    f.rig.bodies = body;
    auto& object = f.object();
    CharacterMotor motor;
    object.motor = &motor;
    object.transform().position.y = 3;
    object.link.ragdoll = true;
    motor.desiredVelocity.x = 4;
    motor.jumpRequested = true;
    Collider3D shapes[]{Collider3D::box({0,2,0},{10,1,10},2)};
    const Queries3D world(shapes);
    for (int i=0; i<20; ++i) {
        CHECK(f.actors.prepare(f.runtime,f.scene,.05f,f.catalog));
        CHECK(!motor.jumpRequested);
        CHECK(motor.step(world,object.transform().position,.05f));
        CHECK(f.actors.finish(f.runtime,f.scene,.05f));
    }
    CHECK(motor.grounded && near(object.transform().position.x,0));
    CHECK(near(f.height(),.1f));
}

void sceneBones() {
    Fixture f;
    Ragdoll3D ragdoll;
    f.object().ragdoll = &ragdoll;
    f.object().link.ragdollFade = .1f;
    auto& arm = f.scene.arm.transform();
    CHECK(f.update() && near(arm.position.x,1.5f));
    RigidBody3D bodies[2]{};
    RagdollPart3D parts[]{{&f.object().transform(),&bodies[0]},{&arm,&bodies[1],0}};
    CHECK(ragdoll.release(parts,{1,0,0}));
    ragdoll.released = true;
    arm.rotation.z = 90;
    CHECK(f.update() && near(f.angle(),45));
    CHECK(f.update() && near(f.angle(),90));
    ragdoll.recover();
    CHECK(ragdoll.pending && ragdoll.valid());
    CHECK(ragdoll.freeze(parts));
    CHECK(bodies[0].fixed && bodies[1].fixed && !bodies[0].vx && !bodies[1].vx);
    ragdoll.pending = ragdoll.released = false;
    CHECK(f.update() && near(f.angle(),45));
    CHECK(f.update() && near(f.angle(),0) && near(arm.rotation.z,0));
    CHECK(ragdoll.trigger());
    ragdoll.recover();
    CHECK(!ragdoll.pending && !ragdoll.released);
}
}

int main() {
    strides();
    states();
    navigation();
    graph();
#if ALPHA_HAS_CHARACTER_LOCOMOTION
    locomotion();
#endif
    motor();
    physicalBones();
    platform();
    sceneBones();
}
