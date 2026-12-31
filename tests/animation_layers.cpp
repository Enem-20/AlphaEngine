#include "Check.hpp"
#include <Alpha/Engine/AnimationActor.hpp>
#include <Alpha/Engine/Authoring/AnimationHeader.hpp>
#include <Alpha/Engine/NavMesh.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Animation;

namespace {
bool closeTo(float a,float b,float tolerance=.001f) { return std::abs(a-b)<tolerance; }
Animation::Asset makeRig() {
    Animation::Asset a;
    a.spatial=true;
    a.bones={{"Root",-1,{},1},{"Arm",0,{{1,0,0},{}},1},{"Hand",1,{{1,0,0},{}},1}};
    a.clips={{"Rest",2,true,{{1,Channel::Roll,{{0,10}}}}},
             {"Wave",1,true,{{0,Channel::X,{{0,7}}},{1,Channel::Roll,{{0,0,Curve::Linear},{1,100}}},
                              {2,Channel::Roll,{{0,80}}}}}};
    return a;
}
void layers() {
    auto a=makeRig();
    a.layers.push_back({1,1,1,0});
    Pose pose[3];
    float values[]{.5f};
    CHECK(Animation::sample(a,{0},1,pose,values));
    CHECK(closeTo(pose[0].local.position.x,0));
    CHECK(closeTo(pose[1].local.rotation.z,30));
    CHECK(closeTo(pose[2].local.rotation.z,40));
    a.layers.front().additive=true;
    a.layers.front().children=false;
    CHECK(Animation::sample(a,{0},1,pose,values));
    CHECK(closeTo(pose[1].local.rotation.z,35));
    CHECK(closeTo(pose[2].local.rotation.z,0));
    a.layers[0].input=4;
    CHECK(!File::validate(a));
}
void transfer() {
    auto a=makeRig(), b=a;
    b.bones[1].name="RightArm";
    b.bones[1].bind.rotation.z=-23;
    b.bones[0].length=2;
    a.clips[1].tracks[0].keys[0].outSlope=3;
    Animation::Asset::Clip clip;
    BoneMap remap[]{{1,1}};
    CHECK(retargetClip(a,1,b,clip,remap));
    CHECK(clip.tracks.size()==3);
    CHECK(closeTo(clip.tracks[0].keys[0].value,14));
    CHECK(closeTo(clip.tracks[0].keys[0].outSlope,6));
    CHECK(closeTo(clip.tracks[1].keys[1].value,77));
    remap[0].target=99;
    CHECK(!retargetClip(a,1,b,clip,remap));
    // A sibling was inserted before the arm. Explicitly drop root motion
    // while preserving the hand's automatic name match at its new index.
    b.bones.insert(b.bones.begin()+1,{"Head",0});
    b.bones[3].parent=2;
    const BoneMap rules[]{{0,BoneMap::skip},{1,2}};
    CHECK(retargetClip(a,1,b,clip,rules));
    CHECK(clip.tracks.size()==2 && clip.tracks[0].bone==2 && clip.tracks[1].bone==3);
    CHECK(closeTo(clip.tracks[0].keys[1].value,77));
    const BoneMap duplicate[]{{1,1},{1,2}};
    CHECK(!retargetClip(a,1,b,clip,duplicate));
    const BoneMap collision[]{{1,3}};
    CHECK(!retargetClip(a,1,b,clip,collision));
}
void groundContact() {
    auto a=makeRig();
    a.feet.push_back({1,2,.5f});
    a.clips[0].tracks.clear();
    a.bones[0].bind.rotation.z=-90;
    Transform world;
    world.position={1,2,0};
    Physics::NavTriangle floor[]{{{{0,0,-1},{2,.4f,-1},{1,.2f,1}}}};
    Physics::NavMesh nav(floor);
    auto ground=[&](Vec3 p,float reach,float& y){ return nav.ground(p,reach,y); };
    Pose pose[3];
    Playback playback;
    CHECK(playback.advance(a,Animator{},1.f/60,pose,world,ground));
    auto sole=Matrix::from(world).point(pose[1].world.point({1,0,0}));
    CHECK(closeTo(sole.y,.2f,.07f));
    CHECK(playback.states.empty());
    world.position.x=10;
    CHECK(playback.advance(a,Animator{},1.f/60,pose,world,ground));
    CHECK(closeTo(pose[1].world.point({1,0,0}).y,-2));
}
void dynamicsTest() {
    auto a=makeRig();
    a.bones[0].bind.position.y=1;
    a.bodies={{0,1,0,1,.1f,0},{1,1,0,2,.1f,0}};
    Pose pose[3];
    Animator animator;
    Playback playback;
    animator.input0=1;
    for (int frame=0;frame<150;++frame)
        CHECK(playback.advance(a,animator,1.f/60,pose));
    CHECK(closeTo(pose[0].world.origin.y,.1f));
    CHECK(pose[1].world.point({1,0,0}).y>.09f);
    CHECK(playback.states.size()==2);
    animator.input0=0;
    CHECK(playback.advance(a,animator,1.f/60,pose));
    CHECK(closeTo(pose[0].world.origin.y,1));
    a.layers.push_back({1,1,.3f});
    a.feet.push_back({2});
    auto text=MUST(File::encode(a));
    auto copy=MUST(File::decode(text));
    CHECK(copy.feet.size()==1 && copy.feet.front().bone==2);
    CHECK(copy.layers.front().clip==1 && copy.bodies[1].input==0);
    CHECK(MUST(File::encode(copy))==text);
    auto header=Authoring::AnimationHeader::encode(copy,"Actor");
    CHECK(header.find("A::Foot feet[]")!=std::string::npos);
    CHECK(header.find("A::Layer layers[]")!=std::string::npos);
    CHECK(header.find("A::Body bodies[]")!=std::string::npos);
    copy.bodies[1].bone=0;
    CHECK(!File::encode(copy));
}
}
int main() {
    layers();
    transfer();
    groundContact();
    dynamicsTest();
}
