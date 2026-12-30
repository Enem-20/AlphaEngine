#include "Check.hpp"
#include <Alpha/Engine/AnimationActor.hpp>
#include <Alpha/Engine/SceneStorage.hpp>
#if !ALPHA_PS1
#include <Alpha/Engine/Authoring/AnimationHeader.hpp>
#include <Alpha/Engine/Authoring/CharacterImpostor.hpp>
#endif

using namespace Alpha::Engine;
using namespace Alpha::Engine::Animation;

namespace {
bool near(float a, float b) { return std::abs(a-b) < .0001f; }

constexpr Rig ordinary{};
constexpr Foot foot[]{{1,1}};
constexpr Rig linked{.feet=foot};
constexpr Character physical{"Near",linked,{}};
constexpr Character plainCatalog[]{{"Near",ordinary,{}}};
constexpr Character reducedCatalog[]{{"Near",ordinary,{},&physical}};
static_assert(!needsPhysicalPose(plainCatalog));
static_assert(needsPhysicalPose(reducedCatalog));

void translatedJoints() {
    Matrix base{};
    base.origin = {3,4,-5};
    base.y.z = -0.f;
    CHECK(base.translationOnly());
    Matrix child{{0,1,0},{-1,0,0},{0,0,1},{2,-4,1}};
    CHECK(!child.translationOnly());
    const auto nested = base.child(child);
    const auto point = nested.point({1,2,3});
    CHECK(point.x == 3 && point.y == 1 && point.z == -1);
    Vec3 local{};
    CHECK(base.local(point,local));
    CHECK(local.x == 0 && local.y == -3 && local.z == 4);
    constexpr ModelVertex vertices[]{{0,2,3,0,1,0,.5f,1}, {1,2,3}, {0,0,0}};
    constexpr Weights weights[]{{{0},{1,-0.f}},{{1},{1}},{{0,1},{.25f,.75f}}};
    const Matrix matrices[]{base,child};
    Skin skin{{},weights,vertices,{}};
    ModelVertex output[3];
    CHECK(skin.deform<false>(matrices,output));
    CHECK(output[0].x==3 && output[0].y==6 && output[0].z==-2 && output[0].u==.5f);
    CHECK(output[1].x==0 && output[1].y==-3 && output[1].z==4);
    CHECK(output[2].x==2.25f && output[2].y==-2 && output[2].z==-.5f);
}

void selection() {
    using Level = CharacterLod::Level;
    CharacterLod lod;
    CHECK(lod.valid());
    CHECK(lod.select({}, {11,0,0}) == Level::Full);
    CHECK(lod.select({}, {0,12,0}) == Level::Reduced);
    CHECK(lod.select({}, {0,0,-36}) == Level::Reduced);
    lod.impostorMaterial[0] = 'm';
    CHECK(lod.select({}, {0,0,-36}) == Level::Impostor);
    lod.enabled = false;
    CHECK(lod.select({}, {0,0,-36}) == Level::Full);
    lod.enabled = true;
    lod.impostorDistance = lod.reducedDistance;
    CHECK(!lod.valid() && lod.select({}, {0,0,-36}) == Level::Full);
    lod.impostorDistance = 36;
    Transform t{{3,0,1},{25,90,5},{2,3,1}};
    ModelVertex quad[4];
    CHECK(lod.billboard(t,{50,0,1},quad));
    const auto frame = Matrix::from(t);
    auto point = [&](int i) { return frame.point({quad[i].x,quad[i].y,quad[i].z}); };
    CHECK(near(point(0).x,3) && near(point(0).z,2) && near(point(1).z,0));
    CHECK(near(point(2).y,6) && near(point(0).y,0));
    CHECK(quad[0].u==0 && quad[0].v==1 && quad[2].u==1 && quad[2].v==0);
    t.scale.z = 0;
    CHECK(!lod.billboard(t,{50,0,1},quad));
    CharacterLod automatic;
    CHECK(!automatic.choose({}, {0,0,35}, {}, true).mix);
    automatic.transition=.08f;
    auto farChoice=automatic.choose({}, {0,0,35}, {}, true);
    CHECK(farChoice.level==Level::Reduced && farChoice.mix>0 && farChoice.mix<1);
    automatic.transition=0;
    CHECK(!automatic.choose({}, {0,0,35}, {}, true).mix);
    CHECK(automatic.choose({}, {0,0,40}, {}, true).level==Level::Impostor);
    automatic.autoImpostor=false;
    CHECK(automatic.choose({}, {0,0,40}, {}, true).level==Level::Reduced);
    automatic.autoImpostor=true;
    automatic.screenSize=true;
    Transform body{};
    CHECK(automatic.choose(body,{0,0,20},{},true).level==Level::Reduced);
    body.scale.y=2;
    CHECK(automatic.choose(body,{0,0,20},{},true).level==Level::Full);
    body.scale.y=1;
    CHECK(automatic.choose(body,{0,0,20},{{},120},true).level==Level::Impostor);
    CHECK(automatic.choose(body,{0,0,-20},{{0,180,0},60},true).level==Level::Reduced);
    automatic.impostorScreen=automatic.reducedScreen;
    CHECK(!automatic.valid());
    const CharacterAtlas atlas{"atlas.mat",2,3,-1};
    unsigned angle{};
    for (unsigned i=0;i<8;++i) {
        CHECK(lod.billboard(body,CharacterAtlas::views[i],quad,&atlas,&angle));
        CHECK(angle==i && near(quad[0].u,(i%4)*.25f) && near(quad[2].v,(i/4)*.5f));
        CHECK(near(quad[0].y,-1) && near(quad[2].y,2));
    }
    body.rotation.y=90;
    CHECK(lod.billboard(body,{4,0,0},quad,&atlas,&angle) && angle==0);
}

#if !ALPHA_PS1
void bake() {
    using namespace Authoring;
    Animation::Asset asset;
    asset.spatial = true;
    asset.bones = {{"Root",-1},{"Hand",0,{{2,0,0}}},{"Tip",1,{{3,0,0}}},{"Foot",0}};
    asset.motionRoot = 0;
    asset.feet = {{3,1}};
    asset.layers = {{3,0}};
    asset.bodies = {{3}};
    asset.clips = {{"Walk",1,true,{{2,Channel::Yaw,{{0,30}}},{3,Channel::Roll,{{0,5}}}}}};
    AnimationPart p;
    p.joints = {{2,{{1,0,0},{0,1,0},{0,0,1},{-5,0,0}}}};
    for (unsigned y = 0; y <= 20; ++y)
        for (unsigned x = 0; x <= 20; ++x) {
            p.vertices.push_back({float(x),float(y),0,0,0,1,x*.05f,y*.05f});
            p.weights.push_back({{0},{1}});
            if (!x || !y) continue;
            auto i = y*21+x;
            p.indices.insert(p.indices.end(),{i-22,i-21,i,i-22,i,i-1});
        }
    AnimationPart parts[]{p,p};
    parts[1].indices = {0,1,22};
    auto reduced = CharacterLodBake::reduce(asset,parts);
    CHECK(reduced.parts.size()==2 && File::validate(reduced.asset));
    auto skin = reduced.skin();
    CHECK(skin.valid(2) && skin.vertices.size()<p.vertices.size() && skin.indices.size()<p.indices.size());
    CHECK(reduced.asset.bones.size()==2 && reduced.asset.bone("Foot")==1);
    CHECK(reduced.asset.feet[0].bone==1 && reduced.asset.layers[0].bone==1 && reduced.asset.bodies[0].bone==1);
    CHECK(reduced.asset.clips[0].tracks.size()==1 && reduced.asset.clips[0].tracks[0].bone==1);
    CHECK(skin.joints[0].bone==0 && near(skin.joints[0].inverse.origin.x,0));
    CHECK(reduced.skin(1).indices.size()==3);
    const auto& low=reduced.parts.front();
    CHECK(low.remap.size()==p.vertices.size());
    CHECK(low.sourceBones==std::vector<unsigned>{0});
    std::vector<Pose> pose(asset.bones.size());
    CHECK(Animation::bind(asset,pose));
    Matrix scratch[1];
    auto morphed=p.vertices;
    CHECK(CharacterMorph::reduce(morphed,skin,low.remap,low.sourceBones,pose,scratch,1));
    for (unsigned i=0;i<morphed.size();++i) {
        const auto& v=skin.vertices[low.remap[i]];
        CHECK(near(v.x,morphed[i].x) && near(v.y,morphed[i].y));
    }
    CHECK(!CharacterMorph::reduce(morphed,skin,{},low.sourceBones,pose,scratch,1));
    auto noImages=[](unsigned,std::size_t){ return DecodedImage{}; };
    auto atlas=CharacterImpostor::bake(asset,parts,16,noImages);
    CHECK(atlas.width==64 && atlas.height==32 && atlas.bitmap().size()==64*32*4+54);
    CHECK(near(atlas.bounds.bottom,-20.f/14));
    CHECK(CharacterImpostor::bake(asset,parts,0,noImages).rgba.empty());
    CHECK(CharacterMorph::flatten(morphed,p.skin(),asset,scratch,{},&atlas.bounds,{}, {0,0,3},1));
    CHECK(near(morphed.back().x,20) && near(morphed.back().y,20));
    for (unsigned i=0;i<8;++i) {
        unsigned solid{};
        for (unsigned y=0;y<16;++y)
            for (unsigned x=0;x<16;++x)
                solid+=atlas.rgba[4*((i/4*16+y)*64+i%4*16+x)+3]!=0;
        CHECK(solid>0 && solid<16*16);
    }
    auto header = AnimationHeader::encode(asset,"Example",parts);
    CHECK(header.contains("#if ALPHA_HAS_CHARACTER_LOD") && header.contains("&Reduced::actor"));
    CHECK(header.find("A::Key keys0_1") == header.rfind("A::Key keys0_1"));
    CHECK(header.contains("parts[1].skin.vertices"));
    atlas.bounds.material="materials/lod/Example.mat";
    auto generated=AnimationHeader::encode(asset,"Example",parts,{},atlas.bounds);
    CHECK(generated.contains("materials/lod/Example.mat") && generated.contains("&atlas"));
    parts[0].weights.front().joints[0] = 2;
    CHECK(CharacterLodBake::reduce(asset,parts).parts.empty());
}
#endif

struct Object {
    Transform world;
    Animator animator{"Hero"};
    SkinnedMeshRenderer renderer;
    CharacterLod lod{.impostorMaterial="sprite.mat"};
    Drawable drawable;
    Material material;
    VertexAttributes attributes;
#if !ALPHA_PS1
    MotionLink* link{};
    Physics::CharacterMotor* motor{};
#endif
    Transform& transform() { return world; }
    template<class T> T* getComponent() {
#if !ALPHA_PS1
        if constexpr (std::is_same_v<T,MotionLink>) return link;
        if constexpr (std::is_same_v<T,Physics::CharacterMotor>) return motor;
#endif
        if constexpr (std::is_same_v<T,Animator>) return &animator;
        if constexpr (std::is_same_v<T,CharacterLod>) return &lod;
        if constexpr (std::is_same_v<T,Drawable>) return &drawable;
        if constexpr (std::is_same_v<T,Material>) return &material;
        if constexpr (std::is_same_v<T,VertexAttributes>) return &attributes;
        return nullptr;
    }
    template<class T> Result<T*> addComponent() { return fail("Unexpected component"); }
};

struct Scene {
#if ALPHA_PS1
    using Storage = Levels::SceneStorage<[](std::string_view) { return 3u; }>;
#else
    using Storage = Levels::SceneStorage;
#endif
    Object actor[3], eye;
    int selected{};
    unsigned revision() const { return 1; }
    int camera(int&) { return selected; }
    Object* object(int&,unsigned) { return &eye; }
    template<class T> Status each(int&,auto visit) {
        if constexpr (std::is_same_v<T,Animator>)
            for (unsigned i=0;i<2;++i)
                if (auto s = visit(i,actor[i],actor[i].animator); !s) return s;
        if constexpr (std::is_same_v<T,SkinnedMeshRenderer>)
            for (unsigned i=0;i<3;++i)
                if (auto s = visit(i,actor[i],actor[i].renderer); !s) return s;
        return {};
    }
};

void actorsAndSprites() {
    constexpr Rig::Bone bones[]{{"Root",-1},{"Arm",0}};
    constexpr Key stride[]{{0,0,Curve::Linear},{1,2}}, roll[]{{0,0,Curve::Linear},{1,90}};
    const Rig::Track tracks[]{{0,Channel::X,stride},{0,Channel::Roll,roll}};
    const Rig::Clip clips[]{{"Walk",1,true,tracks},{"Jump",1,true,{}}};
    const Rig rig{.spatial=true,.bones=bones,.clips=clips,.motionRoot=0};
    const Rig reduced{.spatial=true,.bones={bones,1},.clips=clips,.motionRoot=0};
    constexpr Joint joint[]{{0}};
    constexpr Weights weights[]{{{0},{1}},{{0},{1}},{{0},{1}},{{0},{1}}};
    constexpr ModelVertex vertices[]{{0,0,0},{1,0,0},{1,1,0},{0,1,0}};
    constexpr std::uint32_t indices[]{0,1,2,0,2,3};
    const Part full[]{{{joint,weights,vertices,indices},"skin.slang","full.mat"}};
    const Part low[]{{{joint,{weights,3},{vertices,3},{indices,3}},"skin.slang","low.mat"}};
    const Character simpler{"Hero",reduced,low};
    const CharacterAtlas atlas{"atlas.mat",2,3,0};
    const Character catalog[]{{"Hero",rig,full,&simpler,&atlas}};
    Scene scene;
    auto& a = scene.actor[0];
    auto& b = scene.actor[1];
    auto& child = scene.actor[2];
    a.animator.group = child.renderer.group = 1;
    Actors<Scene> actors;
    int runtime{};
    auto step = [&](float dt=.1f) { MUST(actors.update(runtime,scene,dt,catalog)); };
    scene.eye.world.position.z = 20;
    step();
    CHECK(actors.pose(0).size()==1 && actors.pose(0).data()==actors.pose(1).data());
    CHECK(actors.rig(0)==&reduced);
    CHECK(a.drawable.vertices.size()==3 && a.material.source=="low.mat");
    CHECK(near(a.world.position.x,.2f) && near(b.world.position.x,.2f));
    b.lod.sharePose = false;
    step();
    CHECK(actors.pose(0).data()!=actors.pose(1).data() && near(actors.pose(1)[0].local.rotation.z,18));
    b.lod.sharePose = true;
    step();
    CHECK(actors.pose(0).data()==actors.pose(1).data());
    scene.eye.world.position.z = 40;
    step();
    CHECK(actors.pose(0).empty() && a.drawable.vertices.size()==4 && a.drawable.indices.size()==6);
    CHECK(!actors.rig(0));
    CHECK(a.material.source=="sprite.mat" && a.material.shader.empty() && a.material.parameters.empty());
    CHECK(a.attributes.channels.empty() && child.drawable.empty() && near(a.world.position.x,.8f));
    a.renderer.visible = false;
    step();
    CHECK(a.drawable.empty() && child.material.source=="sprite.mat" && !child.drawable.empty());
    a.renderer.visible = true;
    b.animator.playing = false;
    scene.selected = -1;
    step();
    CHECK(actors.pose(0).size()==2 && actors.pose(1).size()==2);
    CHECK(actors.rig(0)==&rig);
    CHECK(near(actors.pose(0)[0].local.rotation.z,54) && near(actors.pose(1)[0].local.rotation.z,45));
    CHECK(a.drawable.vertices.size()==4 && a.material.source=="full.mat" && child.material.source=="full.mat");
    if constexpr (Skin::hardware()) CHECK(a.material.shader=="skin.slang" && a.attributes.channels.size()==2);
    scene.selected = 0;
    scene.eye.world.position.z = 20;
    b.animator.playing = true;
    step();
    CHECK(actors.pose(0).data()!=actors.pose(1).data());
    CHECK(near(a.world.position.x,1.4f) && near(b.world.position.x,1.2f));
    a.lod.impostorMaterial[0]='\0';
    scene.eye.world.position.z=35;
    step(0);
    if constexpr (Skin::hardware()) CHECK(a.material.shader=="skin.slang");
    a.lod.transition=.08f;
    step(0);
    CHECK(a.material.shader.empty() && a.drawable.vertices.size()==3);
    scene.eye.world.position.z=40;
    step(0);
    CHECK(a.material.source=="atlas.mat" && a.drawable.vertices.size()==4 && near(a.drawable.vertices[1].u,.25f));
    scene.eye.world.position.z=20;
    step(0);
    CHECK(a.material.source=="low.mat" && a.drawable.vertices.size()==3);
    if constexpr (Skin::hardware()) CHECK(a.material.shader=="skin.slang" && a.attributes.channels.size()==2);
#if !ALPHA_PS1
    // A motor may select another clip between preparation and drawing.
    // Its change must not mutate the other actor's copy of this sample.
    Actors<Scene> driven;
    MotionLink link{.fade=0};
    Physics::CharacterMotor motor{.desiredVelocity={1,0,0}};
    a.link = &link;
    a.motor = &motor;
    MUST(driven.prepare(runtime,scene,.1f,catalog));
    CHECK(near(motor.rootMotion.x,.2f) && driven.pose(0).data()!=driven.pose(1).data());
    motor.initialized = true;
    motor.grounded = false;
    MUST(driven.finish(runtime,scene,.1f));
    CHECK(near(driven.pose(0)[0].local.rotation.z,0) && near(driven.pose(1)[0].local.rotation.z,9));
    scene.eye.world.position.z = 40;
    MUST(driven.prepare(runtime,scene,.1f,catalog));
    motor.grounded = true;
    MUST(driven.finish(runtime,scene,.1f));
    CHECK(driven.pose(0).empty() && link.state==MotionLink::State::Walk);
#endif
}
}

int main() {
    translatedJoints();
    selection();
#if !ALPHA_PS1
    bake();
#endif
    actorsAndSprites();
}
