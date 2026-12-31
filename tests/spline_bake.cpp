#include <Alpha/Engine/Authoring/AssetPaths.hpp>
#include "Check.hpp"
#include <Alpha/Engine/Authoring/LevelFormat.hpp>
#include <Alpha/Engine/Authoring/SceneBuild.hpp>
#include <Alpha/Engine/Authoring/SplineBake.hpp>
#include <Alpha/Engine/Authoring/SplineRails.hpp>
#include <filesystem>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Authoring;

namespace {
static_assert(splineSource("splines/nested/rail.spline.json"));
static_assert(bakedSource("splines/rail.spline.json"));
static_assert(!bakedSource("other/rail.spline.json"));
static_assert(!splineSource("splines/rail.spline.json.bak"));
using Kind = SplineSettings::Kind;
SplineAsset sample(Kind kind) {
    SplineAsset asset;
    asset.scene = "Start";
    asset.points = {{0,0,0},{0,0,5},{5,0,5}};
    asset.settings.kind = kind;
    return asset;
}

void curves() {
    auto asset = sample(Kind::Rail);
    CHECK(asset.path().valid() && asset.path().segments()==2);
    CHECK(asset.path().position(1).x==5 && asset.path().position(.5f).z==5);
    auto direction = asset.path().tangent(.5f);
    CHECK(std::abs(direction.x-.7071f)<.0001f && std::abs(direction.z-.7071f)<.0001f);
    auto linear = asset.path();
    linear.smooth = false;
    CHECK(linear.position(.25f).z==2.5f && linear.tangent(.75f).x==1);
    CHECK(linear.position(-1).z==0 && linear.position(2).x==5);
    CHECK(!Spline3D{}.valid() && Spline3D{}.position(.5f).x==0);
    asset.closed = true;
    CHECK(asset.path().segments()==3 && asset.path().position(1).x==0);
    CHECK(asset.path().tangent(1).z==asset.path().tangent(0).z);
    auto encoded = MUST(asset.encode());
    CHECK(MUST(MUST(SplineAsset::decode(encoded)).encode())==encoded);
    asset.points.push_back(asset.points.front());
    CHECK_ERROR(asset.encode());
    asset.points.back() = {NAN,0,0};
    CHECK_ERROR(asset.encode());
    CHECK_ERROR(SplineAsset::decode("{}"));
    CHECK_ERROR(SplineAsset::decode(R"({"version":1,"scene":"S","points":[[0,0,0],[1,1,1]],"settings":{"kind":"rail"}})"));
    CHECK_ERROR(SplineAsset::decode(R"({"id":9,"version":1,"scene":"S","points":[[0,0,0],[1,1,1]],"settings":{"kind":"unknown"}})"));
    auto rail = sample(Kind::Rail);
    CHECK(MUST(SplineBake::build(rail)).objects.empty());
    SplineAsset other = sample(Kind::Road);
    other.scene = "Other";
    std::array assets{rail,other};
    CHECK_ERROR(SplineRails::generate(assets));
    assets[1].id = 2;
    const auto header = MUST(SplineRails::generate(assets));
    CHECK(header.contains("case 1:") && !header.contains("case 2:"));
    std::swap(assets[0],assets[1]);
    CHECK(MUST(SplineRails::generate(assets))==header);
}

void geometry() {
    auto strip=sample(Kind::Road);
    strip.points={{-7,0,0},{-2,0,0},{7,0,0}};
    strip.settings.width=2.8f;
    strip.settings.spacing=3.5f;
    const auto flat=MUST(SplineBake::build(strip));
    CHECK(flat.triangles==2 && flat.files.size()==1 && flat.objects.size()==1);
    const auto& floor=flat.objects.front();
    CHECK(floor.x==0 && floor.y==-1 && floor.z==0 && floor.box.x==14 && floor.box.y==.02f && floor.box.z==2.8f);
    strip.settings.collision=false;
    const auto visual=MUST(SplineBake::build(strip));
    CHECK(visual.triangles==2 && !visual.objects[0].collision && visual.objects[0].box.x==0);
    strip.settings.collision=true;
    strip.points={{0,0,0},{0,0,5}};
    strip.settings.kind=Kind::Fence;
    const auto fence=MUST(SplineBake::build(strip));
    CHECK(fence.objects.size()==5 && fence.files.size()==3);
    CHECK(fence.triangles==12*fence.objects.size());
    CHECK(fence.objects[0].box.z==5 && fence.objects[2].model==fence.objects[4].model);
    CHECK(fence.objects[2].z==0 && fence.objects[3].z==250 && fence.objects.back().z==500);
    strip.settings.kind=Kind::Bridge;
    const auto bridge=MUST(SplineBake::build(strip));
    CHECK(bridge.objects.size()==9 && bridge.files.size()==4);
    CHECK(bridge.objects[0].box.y==strip.settings.thickness && bridge.objects[0].y==-10);
    CHECK(bridge.objects[3].model==bridge.objects.back().model);
    SplineAsset road = sample(Kind::Road);
    road.smooth = false;
    road.settings.spacing=.5f;
    road.settings.material="materials/cobble.mat";
    const auto base = MUST(SplineBake::build(road));
    CHECK(base.triangles==4 && base.files.size()==base.objects.size() && base.bytes);
    CHECK(base.objects[0].material==road.settings.material && base.objects[0].collision);
    CHECK(base.objects[0].box.x==0);
    CHECK(base.files==MUST(SplineBake::build(road)).files);
    auto copy = road;
    copy.id = 2;
    CHECK(base.directory!=MUST(SplineBake::build(copy)).directory);
    for (auto kind : {Kind::Road, Kind::Bridge, Kind::Fence}) {
        auto asset = sample(kind);
        asset.points = {{0,0,0},{0,2,12},{4,2,25}};
        const auto bake = MUST(SplineBake::build(asset));
        CHECK(bake.files.size()==bake.objects.size() && bake.triangles);
        if (kind!=Kind::Road) CHECK(bake.triangles>base.triangles);
        unsigned triangles{}, bytes{};
        for (unsigned i=0; i<bake.files.size(); ++i) {
            const auto& file=bake.files[i];
            const auto& object=bake.objects[i];
            CHECK(modelPath(file.path) && object.model==file.path && object.collision);
            CHECK(object.name==SplineBake::prefix(asset.id)+std::to_string(i));
            const auto layout=MUST(model_source::validate(std::as_bytes(std::span(file.bytes))));
            CHECK(layout.vertices<=256 && layout.indices<=256*3);
            triangles+=unsigned(layout.indices/3);
            bytes+=unsigned(file.bytes.size());
        }
        CHECK(bake.triangles==triangles && bake.bytes==bytes);
    }
    auto scatter = sample(Kind::Scatter);
    CHECK_ERROR(scatter.encode());
    scatter.smooth=false;
    scatter.settings.collision=false;
    scatter.settings.model="models/tree.obj";
    const auto placed=MUST(SplineBake::build(scatter));
    CHECK(placed.files.empty() && placed.objects.size()==6);
    CHECK(placed.objects[0].model=="models/tree.obj" && !placed.objects[0].collision);
    CHECK(placed.objects[1].z==200 && placed.objects[3].x==100 && placed.objects[3].ry==-90);
    scatter.closed=true;
    scatter.points.push_back({5,0,0});
    const auto loop=MUST(SplineBake::build(scatter));
    CHECK(loop.objects.size()==10 && loop.objects.back().x==200);
    scatter.settings.model="models/../unsafe.obj";
    CHECK_ERROR(SplineBake::build(scatter));
    road.points={{0,0,0},{0,5,0}};
    CHECK_ERROR(SplineBake::build(road));
    road.points={{0,0,0},{0,0,5},{0,0,0}};
    CHECK_ERROR(SplineBake::build(road));
    road.points={{0,0,-1000},{0,0,1000},{1,0,1000}};
    road.smooth=true;
    road.settings.spacing=.05f;
    CHECK_ERROR(SplineBake::build(road));
    road.settings.spacing=0;
    CHECK_ERROR(SplineBake::build(road));
}

void play() {
    auto floor = MUST(Alpha::Json::Codec{}.parse(R"({"name":"Ground","role":"Empty3D","id":3,
        "x":0,"y":-50,"z":0,"rx":0,"ry":0,"rz":0,"width":7000,"height":100,"depth":8800,
        "scaleX":0.5,"components":[{"type":"RigidBody3D","fields":[{"name":"fixed","value":1}]}]})"));
    MUST(SceneFiles::normalizeObject(floor));
    auto ground = MUST(fromValue<SceneObject<LevelFormat>>(floor));
    const auto dimensions = ground.placement().transform().scale;
    CHECK(!ground.renderable() && dimensions.x == 35 && dimensions.y == 1 && dimensions.z == 88);
    const auto folder=std::filesystem::temp_directory_path() / ("alpha-spline-"+std::to_string(std::random_device{}()));
    CHECK(std::filesystem::create_directory(folder));
    const auto file=folder/"spline-objects.json";
    SceneProject<LevelFormat> project;
    auto& scene=project.scenes.emplace_back();
    scene.name="Start";
    auto& camera=scene.objects.emplace_back();
    camera.name="Eye";
    camera.id=1;
    camera.parts="Camera";
    camera.width=60;
    camera.height=100;
    camera.color="#ffffff";
    MUST(project.validate());
    SceneBuild<LevelFormat> build;
    MUST(build.prepare(project,folder,file));
    CHECK(build.levels()[0].count==1);
    const std::string json=R"({"Start":[{"name":"Spline 7.0","id":9,"parent":0,"role":"Model",
        "x":100,"y":120,"z":0,"rx":0,"ry":90,"rz":0,"width":100,"height":100,"depth":100,
        "color":"#45ccf0","material":"materials/wood.mat","model":"models/splines/7/one.amesh",
        "components":[{"type":"MeshCollider3D","fields":[{"name":"twoSided","value":1}]}]}]})";
    MUST(writeDocumentFile(file,json));
    auto reject=[](const LevelFormat::Component&) -> Status {return fail("Unsupported component");};
    CHECK_ERROR(build.prepare(project,folder,file,reject));
    CHECK(build.levels().empty());
    MUST(build.prepare(project,folder,file));
    CHECK(scene.objects.size()==1 && build.levels().size()==1);
    const auto& level=build.levels()[0];
    CHECK(level.count==2 && level.sourceIds[0]==1 && level.sourceIds[1]==9);
    CHECK(level.objects[0].name==camera.name.c_str() && level.camera==0);
    const auto& model=level.objects[1];
    CHECK(model.role==Levels::Role::Model && model.parent==-1 && model.x==100 && model.rotation.y==90);
    CHECK(model.componentCount==1 && model.components[0].type=="MeshCollider3D");
    CHECK_ERROR(build.validateAdditions(reject));
    auto bad=json;
    bad.replace(bad.find("\"id\":9"),6,"\"id\":1");
    MUST(writeDocumentFile(file,bad));
    CHECK(std::string_view(model.model)=="models/splines/7/one.amesh" &&
          std::string_view(model.material)=="materials/wood.mat");
    CHECK_ERROR(build.prepare(project,folder,file));
    CHECK(build.levels().empty() && scene.objects.size()==1);
    std::string box=R"({"Start":[{"name":"Flat","id":8,"role":"Model","parent":0,
        "x":0,"y":-1,"z":0,"rx":0,"ry":0,"rz":0,"width":100,"height":100,"depth":100,
        "color":"#ffffff","material":"","model":"models/splines/8/road.amesh",
        "components":[{"type":"RigidBody3D","fields":[{"name":"fixed","value":1}]},
                      {"type":"ColliderSize","fields":[{"name":"width","value":14},
                         {"name":"height","value":0.02},{"name":"depth","value":2.8}]}]}]})";
    MUST(writeDocumentFile(file,box));
    MUST(build.prepare(project,folder,file));
    CHECK(build.levels()[0].objects[1].componentCount==2 && build.levels()[0].objects[1].y==-1);
    box[box.find("\"value\":1")+8]='0';
    MUST(writeDocumentFile(file,box));
    CHECK_ERROR(build.prepare(project,folder,file));
    MUST(writeDocumentFile(file,R"({"Unknown":[]})"));
    CHECK_ERROR(build.prepare(project,folder,file));
    MUST(build.prepare(project,folder));
    CHECK(build.levels()[0].count==1);
    std::filesystem::remove_all(folder);
}
}

int main() {
    curves();
    geometry();
    play();
}
