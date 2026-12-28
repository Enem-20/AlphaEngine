#pragma once
#include "AnimationStorage.hpp"
#include <Alpha/Engine/Drawable.hpp>

namespace Editor {
inline Alpha::Engine::Status checkAnimationMotion(const std::filesystem::path& root) {
    using namespace Alpha::Engine;
    constexpr auto fbx = R"(; FBX 7.4.0 project file
FBXHeaderExtension:  {
    FBXHeaderVersion: 1003
    FBXVersion: 7400
}
Objects: {
    Model: 1, "Model::Root", "LimbNode" {
        Properties70: {
            P: "Lcl Translation", "Lcl Translation", "", "A", 2,0,0
        }
    }
    Model: 2, "Model::Hand", "LimbNode" {
        Properties70: {
            P: "Lcl Translation", "Lcl Translation", "", "A", 1,0,0
        }
    }
    AnimationStack: 3, "AnimStack::Move", "" {
        Properties70: {
            P: "LocalStart", "KTime", "Time", "",0
            P: "LocalStop", "KTime", "Time", "",46186158000
        }
    }
    AnimationLayer: 4, "AnimLayer::BaseLayer", "" { }
    AnimationCurveNode: 5, "AnimCurveNode::T", "" {
        Properties70: {
            P: "d|X", "Number", "", "A", 2
        }
    }
    AnimationCurve: 6, "AnimCurve::T", "" {
        Default: 2
        KeyVer: 4008
        KeyTime: *2 { a: 0,46186158000 }
        KeyValueFloat: *2 { a: 2,4 }
        KeyAttrFlags: *2 { a: 4,4 }
        KeyAttrDataFloat: *8 { a: 0,0,0,0,0,0,0,0 }
        KeyAttrRefCount: *2 { a: 1,1 }
    }
}
Connections: {
    C: "OO",1,0
    C: "OO",2,1
    C: "OO",4,3
    C: "OO",5,4
    C: "OP",5,1,"Lcl Translation"
    C: "OP",6,5,"d|X"
}
)";
    constexpr auto gltf = R"({"asset":{"version":"2.0"},
"nodes":[{"name":"Hip"},{"name":"Body",
"skin":0,
"mesh":0}],
"skins":[{"joints":[0]}],
"meshes":[{"primitives":[{"attributes":{"POSITION":2,
"JOINTS_0":4,
"WEIGHTS_0":5}}]}],
"buffers":[{"byteLength":160,
"uri":"data:application/octet-stream;base64,AAAAAAAAgD8AAAAAAAAAAAAAAAAAAABAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAA=="}],
"bufferViews":[{"buffer":0,
"byteOffset":0,
"byteLength":8},{"buffer":0,
"byteOffset":8,
"byteLength":24},{"buffer":0,
"byteOffset":32,
"byteLength":36},{"buffer":0,
"byteOffset":68,
"byteLength":32},{"buffer":0,
"byteOffset":100,
"byteLength":12},{"buffer":0,
"byteOffset":112,
"byteLength":48}],
"accessors":[{"bufferView":0,
"componentType":5126,
"count":2,
"type":"SCALAR"},{"bufferView":1,
"componentType":5126,
"count":2,
"type":"VEC3"},{"bufferView":2,
"componentType":5126,
"count":3,
"type":"VEC3"},{"bufferView":3,
"componentType":5126,
"count":2,
"type":"VEC4"},{"bufferView":4,
"componentType":5121,
"count":3,
"type":"VEC4"},{"bufferView":5,
"componentType":5126,
"count":3,
"type":"VEC4"}],
"animations":[{"name":"Walk",
"samplers":[{"input":0,
"output":1}],
"channels":[{"sampler":0,
"target":{"node":0,
"path":"translation"}}]},{"name":"Turn",
"samplers":[{"input":0,
"output":3}],
"channels":[{"sampler":0,
"target":{"node":0,
"path":"rotation"}}]}]})";
    auto close = [](float a,float b){return std::abs(a-b)<.001f;};
    Anim::Pose pose[2];
    auto tree = Authoring::AnimationFBX::read(fbx);
    if (!tree || tree->asset.bones.size()!=2 || tree->asset.bones[1].parent!=0 ||
        !Anim::sample(tree->asset,{},.5f,pose) || !close(pose[1].world.origin.x,4))
        return fail("FBX hierarchy or animated channel");
    if (Authoring::AnimationGLTF::read(R"({"asset":{"version":"2.0"},"nodes":[{"children":[0]}]})") ||
        Authoring::AnimationGLTF::read(R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":4,"uri":"../a"}]})",root))
        return fail("Invalid glTF hierarchy or unsafe buffer accepted");
    auto parsed = Authoring::AnimationGLTF::read(gltf);
    if (!parsed) return fail(parsed.error());
    auto& rig = parsed->asset;
    if (rig.bones.size()!=2 || rig.clips.size()!=2 || !Anim::sample(rig,{1},.5f,pose) ||
        !close(pose[0].world.x.y,1)) return fail("glTF quaternion interpolation");
    rig.motionRoot=0;
    rig.transitions.push_back({{0},{1},Anim::Trigger::Above,0,.5f,.15f});
    auto json = Anim::File::encode(rig);
    auto copy = Anim::File::decode(json ? *json : "");
    if (!copy || copy->transitions.size()!=1 || copy->motionRoot!=0) return fail("State serialization");
    Anim::Controller controller;
    float input[]{0};
    if (!controller.update(*copy,1.25f,pose,input) || !close(controller.delta.x,2.5f) ||
        !close(pose[0].world.origin.x,0)) return fail("Looping root motion");
    input[0]=1;
    if (!controller.update(*copy,.1f,pose,input) || controller.player.target.index!=1 ||
        !close(controller.player.transition,.15f)) return fail("Animation state transition");
    auto skin = parsed->skin();
    Drawable draw;
    VertexAttributes attributes;
    Material material;
    Anim::Matrix matrices[1];
    if (!Anim::sample(rig,{},.5f,pose) || !skin.prepare(2,draw,&attributes) ||
        attributes.channels.size()!=2 || !skin.apply(pose,matrices,draw,&material) ||
        material.parameters.size()!=1 || material.parameters[0].rows.size()!=12 ||
        !close(material.parameters[0].rows[3],1) || !close(draw.vertices[1].x,1))
        return fail("GPU skin palette or attributes");
    if (!skin.prepare(2,draw,&attributes,false) || !skin.apply(pose,matrices,draw,&material,false) ||
        !close(draw.vertices[1].x,2) || skin.apply(pose,{},draw,&material,false))
        return fail("Software skin deformation or capacity");
    std::error_code ec;
    std::filesystem::create_directories(root/"animation-sources",ec);
    if (ec || !createDocumentFile(root/"animation-sources/Test.gltf",gltf)) return fail("Cannot prepare animation source");
    rig.skinSource = "animation-sources/Test.gltf";
    AnimationStorage storage(root);
    if (storage.sources() != std::vector<std::string>{rig.skinSource} || storage.model("../Test.gltf",30))
        return fail("Animation source directory");
    if (!storage.header(rig,"Walk") || !std::filesystem::exists(root/"assets/shaders/Walk_skin.slang") ||
        storage.header(rig,"Walk")) return fail("Export rig with shader or collision protection");
    Anim::Asset test;
    test.bones = {{"Root"},{"Elbow",0,{{1,0,0}}}};
    for (bool spatial : {false,true}) {
        test.spatial = spatial;
        Vec3 goal = spatial ? Vec3{1,0,1} : Vec3{1,1,0};
        if (!Anim::bind(test,pose) || !Anim::IK{1,2,12,goal}.solve(test,pose)) return fail("IK chain");
        auto tip = pose[1].world.point({1,0,0});
        if (!close(tip.x,goal.x) || !close(tip.y,goal.y) || !close(tip.z,goal.z))
            return fail("Unexpected IK effector position");
    }
    return {};
}
}
