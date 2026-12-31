#pragma once
#include "AnimationStorage.hpp"
#include "AnimationGraph.hpp"
#include <Alpha/Engine/Authoring/AnimationPreview.hpp>
#include <Alpha/Engine/Authoring/SceneObject.hpp>
#include <Alpha/Engine/Authoring/LevelFormat.hpp>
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
"materials":[{"name":"Body"},{"name":"Coat"}],
"meshes":[{"primitives":[{"material":0,"attributes":{"POSITION":2,
"JOINTS_0":4,
"WEIGHTS_0":5}},{"material":1,"attributes":{"POSITION":2,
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
    const Anim::Part slot{parsed->skin(),nullptr,"materials/skin.mat"};
    SkinnedMeshRenderer renderer;
    if (std::string_view(slot.materialPath(renderer))!="materials/skin.mat")
        return fail("Imported character material missing");
    renderer.material[0]='x';
    if (std::string_view(slot.materialPath(renderer))!="x")
        return fail("Explicit skinned mesh material must override imported material");
    if (parsed->parts.size()!=2 || parsed->parts[1].material!="Coat" ||
        parsed->skin(1).vertices.size()!=3 || !parsed->skin(2).vertices.empty())
        return fail("Missing material or geometry in second primitive");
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
    {
        auto swapped=rig;
        std::swap(swapped.bones[0],swapped.bones[1]);
        for (auto& clip:swapped.clips)
            for (auto& track:clip.tracks) track.bone=1-track.bone;
        swapped.motionRoot=1;
        auto rebound=Authoring::AnimationImport::rebind(root,swapped);
        if (!rebound || !Anim::sample(rebound->asset,{},.5f,pose))
            return fail("Rebinding reordered skeleton");
        for (const auto& part:rebound->parts) {
            ModelVertex vertices[3];
            if (part.joints[0].bone!=1 || part.weights[0].joints[0]!=0 ||
                !part.skin().palette(pose,matrices) || !part.skin().deform(matrices,vertices) ||
                !close(vertices[1].x,2)) return fail("Permuted skin changed deformation");
        }
        swapped.bones[1].parent=0;
        if (Authoring::AnimationImport::rebind(root,swapped)) return fail("Changed skin parent accepted");
        swapped.bones[1].parent=-1;
        swapped.bones[1].name="Renamed";
        if (Authoring::AnimationImport::rebind(root,swapped)) return fail("Missing skin bone accepted");
    }
    AnimationDocument doc;
    doc.install(rig);
    if (!AnimationGraph::connect(doc,{1},{0},2) || doc.asset().transitions.size()!=2 ||
        AnimationGraph::connect(doc,{0},{0},2)) return fail("Graph link creation or invalid self-link");
    doc.undo(false);
    if (doc.asset().transitions.size()!=1) return fail("Undo graph link");
    doc.undo(true);
    if (doc.asset().transitions.size()!=2) return fail("Redo graph link");
    if (!doc.edit("Preview",[](auto& data){data.motionRoot=-1;}) || !storage.save(doc,"Walk"))
        return fail("Saving character preview");
    using SceneItem = Authoring::SceneObject<Authoring::LevelFormat>;
    std::vector<SceneItem> items(2);
    for (auto& item : items) item.width=item.height=item.depth=100;
    items[0].components = {{"Animator",{{"rig",0,"Walk"},{"group",42}}},
                           {"SkinnedMeshRenderer",{{"material",0,"materials/body.mat"}}}};
    items[1].components = {{"SkinnedMeshRenderer",{{"group",42},{"part",1},{"material",0,"materials/coat.mat"}}}};
    Authoring::AnimationPreview preview;
    preview.update(root,1,items,.5f);
    if (!preview.error().empty()) return fail(preview.error());
    if (preview.meshes.size()!=2 || !close(preview.meshes[0].vertices[1].x,2) ||
        !close(preview.meshes[1].vertices[1].x,2) || preview.meshes[1].material!="materials/coat.mat")
        return fail("Animated scene preview did not share a pose");
    items[0].components[0].fields.push_back({"playing",0});
    preview.update(root,1,items,.25f);
    if (preview.meshes.size()!=2 || !close(preview.meshes[1].vertices[1].x,2)) return fail("Preview pause");
    items[0].components.push_back({"CharacterLod",{{"impostorMaterial",0,"materials/far.mat"}}});
    auto& fields=items[0].components.back().fields;
    fields.push_back({"reducedDistance",50});
    if (Authoring::characterLodFields(fields)) return fail("Inverted LOD distance accepted");
    fields.back()={"impostorMaterial",0,"../bad.mat"};
    if (Authoring::characterLodFields(fields)) return fail("Duplicate LOD field accepted");
    fields.pop_back();
    preview.update(root,1,items,.25f,{0,0,100});
    if (!preview.error().empty()) return fail(preview.error());
    if (preview.meshes.size()!=1 || preview.meshes.front().indices.size()!=6 ||
        preview.meshes.front().material!="materials/far.mat" || preview.meshes.front().bones)
        return fail("Expected one character sprite for all material slots");
    preview.update(root,1,items,.25f,{0,0,2});
    if (preview.meshes.size()!=2 || !close(preview.meshes[1].vertices[1].x,2) || !preview.meshes.front().bones)
        return fail("Preview lost the paused pose after switching LOD");
    fields={{"screenSize",1}};
    preview.update(root,1,items,.25f,{0,0,100});
    if (!preview.error().empty() || preview.meshes.size()!=1 || !preview.meshes.front().atlas ||
        preview.meshes.front().angle!=0 || preview.meshes.front().coverage>.05f)
        return fail("Expected automatically generated directional character sprite");
    auto atlas=preview.meshes.front().atlas;
    preview.update(root,1,items,.25f,{100,0,0},60,{0,90,0});
    if (preview.meshes.size()!=1 || preview.meshes.front().atlas!=atlas || preview.meshes.front().angle!=2)
        return fail("Rotating the camera must reuse its atlas and select the matching cell");
    preview.update(root,1,items,.25f,{0,0,100},4);
    if (preview.meshes.size()!=2 || preview.meshes.front().atlas || !preview.meshes.front().bones)
        return fail("A narrower FOV must restore character detail");
    items[0].components.pop_back();
    items[1].components[0].fields[1].value=2;
    preview.update(root,1,items,.25f);
    if (preview.meshes.size()!=1 || preview.error().empty()) return fail("Preview accepted missing mesh");
    items.clear();
    preview.update(root,2,items,.25f);
    if (!preview.meshes.empty() || !preview.error().empty()) return fail("Stale preview on scene switch");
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
