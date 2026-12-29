#include "Check.hpp"
#include <Alpha/Engine/Authoring/LevelFormat.hpp>
#include <Alpha/Engine/Authoring/SceneProject.hpp>
#include <Alpha/Engine/Authoring/TerrainScene.hpp>
#include <Alpha/Engine/Authoring/WorldFiles.hpp>
#include <Alpha/Engine/CollisionGeometry.hpp>
#include <Alpha/Engine/GameMesh.hpp>
#include <filesystem>
#include <fstream>
#include <set>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Authoring;

namespace {
using Document = Scene<LevelFormat>;
using Mesh = model_source::Buffer;

bool closeEnough(float a,float b) {return std::abs(a-b)<.0001f;}

void editing() {
    Terrain t;
    CHECK(t.valid());
    CHECK(t.brush(TerrainTool::Raise,4,4,2,2));
    CHECK(t.height(4,4)==2 && t.height(3,4)==1.5f && t.height(2,4)==0);
    CHECK(t.brush(TerrainTool::Smooth,4,4,2,1));
    CHECK(t.height(4,4)<2 && t.height(3,4)==t.height(5,4));
    CHECK(t.brush(TerrainTool::Lower,4,4,1,4));
    CHECK(t.height(4,4)<0);
    CHECK(t.brush(TerrainTool::Flatten,4,4,1,1,0,3));
    CHECK(t.height(4,4)==3);
    CHECK(t.brush(TerrainTool::Paint,.5f,.5f,1,1,2));
    CHECK(t.paint[0]==2 && t.paint[1]==0);
    CHECK(!t.brush(TerrainTool::Paint,.5f,.5f,1,1,4));
    CHECK(!t.brush(TerrainTool::Raise,-1,0,1,1));
    CHECK_ERROR(t.resize(129));
    MUST(t.resize(32));
    CHECK(t.height(8,8)==3 && t.paint[0]==2 && t.paint[1]==2 && t.paint[2]==0);
    t.seed=0xffffffff;
    t.layers[2].material="materials/clay.mat";
    CHECK(MUST(Terrain::decode(MUST(t.encode())))==t);
    t.layers[2].material="../invalid.mat";
    CHECK_ERROR(t.encode());
    t.layers[2].material.clear();
    t.paint[1]=4;
    CHECK_ERROR(t.encode());
    CHECK_ERROR(Terrain::decode("{}"));
    CHECK_ERROR(TerrainBake::build(Terrain{},"../other"));
    Terrain fine;
    fine.heights[0]=1;
    fine.heights[fine.cells+2]=2;
    float y{};
    CHECK(fine.ground(-7.75f,-7.75f,y) && closeEnough(y,.5f));
    CHECK(fine.ground(-7.25f,-7.25f,y) && closeEnough(y,1));
    CHECK(!fine.ground(9,0,y));
}

Mesh decode(const TerrainBake& bake,std::string_view path) {
    auto found=std::ranges::find(bake.files,path,&TerrainBake::File::path);
    CHECK(found!=bake.files.end());
    const auto& data=found->bytes;
    auto size=MUST(model_source::validate(std::as_bytes(std::span(data))));
    Mesh result;
    result.vertices.resize(size.vertices);
    result.indices.resize(size.indices);
    auto bytes=size.vertices*sizeof(ModelVertex);
    std::memcpy(result.points(),data.data()+12,bytes);
    std::memcpy(result.elements(),data.data()+12+bytes,size.indices*4);
    return result;
}

void checkBounds(const TerrainBake& bake) {
    for (const auto& part : bake.objects) {
        CHECK(part.radius>0);
        for (const auto* file : {&part.model,&part.medium,&part.distant}) {
            auto mesh=decode(bake,*file);
            for (auto p : mesh.vertices)
                CHECK(p.x*p.x+p.y*p.y+p.z*p.z<=part.radius*part.radius);
        }
    }
}

void geometry() {
    Terrain t;
    t.grass=t.trees=0;
    CHECK(t.brush(TerrainTool::Raise,8,4,4,1));
    auto bake=MUST(TerrainBake::build(t,"A"));
    checkBounds(bake);
    CHECK(bake.tiles.size()==4 && bake.objects.size()==4);
    CHECK(bake.triangles==16*16*2);
    const auto& tile=bake.tiles.front();
    CHECK(tile.triangles==128 && tile.medium<tile.triangles && tile.distant<tile.medium);
    const auto& left=bake.objects[0];
    const auto& right=bake.objects[1];
    auto vertices=[&](const auto& object,const std::string& path) {
        std::set<std::pair<float,float>> seam;
        auto model=decode(bake,path);
        for (const auto& p:model.vertices) {
            if (closeEnough(p.x+object.x*.01f,0)) seam.emplace(p.z+object.z*.01f,p.y+object.y*.01f);
            CHECK(p.ny>0);
        }
        float area{};
        for (unsigned i=0;i<model.indices.size();i+=3) {
            auto& a=model.vertices[model.indices[i]];
            auto& b=model.vertices[model.indices[i+1]];
            auto& c=model.vertices[model.indices[i+2]];
            float twice=(b.z-a.z)*(c.x-a.x)-(c.z-a.z)*(b.x-a.x);
            CHECK(twice>0);
            area+=twice*.5f;
        }
        CHECK(closeEnough(area,64));
        return seam;
    };
    auto seam=vertices(left,left.model);
    CHECK(seam.size()==9);
    CHECK(vertices(right,right.medium)==seam);
    CHECK(vertices(right,right.distant)==seam);
    auto data=decode(bake,left.model);
    Physics::CollisionGeometry collider({data.vertices,data.indices},
        {{left.x*.01f,left.y*.01f,left.z*.01f}});
    CHECK(collider.valid());
    auto ball=Physics::Collider3D::sphere({-6,4,-3},.25f);
    auto hit=collider.cast(ball,{0,-10,0},Physics::MeshCollider3D{});
    CHECK(hit && closeEnough(hit.fraction,.375f));
    CHECK(t.brush(TerrainTool::Paint,.5f,.5f,1,1,2));
    t.layers[2].material="materials/rock.mat";
    t.collision=false;
    auto paint=MUST(TerrainBake::build(t,"A"));
    CHECK(paint.triangles==bake.triangles && paint.objects.size()==5);
    CHECK(paint.objects[1].material=="materials/rock.mat");
    for (const auto& item:paint.objects) CHECK(!item.collision);
    MUST(t.resize(19));
    auto partial=MUST(TerrainBake::build(t,"Edge"));
    CHECK(partial.tiles.size()==9 && partial.triangles==19*19*2);
    checkBounds(partial);
    Terrain flat;
    flat.grass=flat.trees=0;
    flat.tile=16;
    auto plane=MUST(TerrainBake::build(flat,"Flat"));
    CHECK(plane.tiles.front().distant==4*flat.tile);
    const auto& ground=plane.objects.front();
    auto coarse=decode(plane,ground.distant);
    CHECK(coarse.vertices.size()==4*flat.tile+1);
    CHECK(flat.brush(TerrainTool::Raise,4,4,2,1));
    auto hill=MUST(TerrainBake::build(flat,"Hill"));
    CHECK(hill.tiles.front().distant>plane.tiles.front().distant);
}

void vegetation() {
    Terrain t;
    t.grass=t.trees=1;
    auto all=MUST(TerrainBake::build(t,"Plants"));
    checkBounds(all);
    CHECK(all.grass==256 && all.trees==256);
    CHECK(MUST(TerrainBake::build(t,"Plants")).files==all.files);
    for (const auto& file:all.files) {
        auto size=MUST(model_source::validate(std::as_bytes(std::span(file.bytes))));
        CHECK(size.vertices<=256 && size.indices<=3*256);
    }
    t.seed+=1;
    CHECK(MUST(TerrainBake::build(t,"Plants")).files!=all.files);
    CHECK(t.brush(TerrainTool::Paint,4,4,40,1,2));
    auto rocks=MUST(TerrainBake::build(t,"Plants"));
    CHECK(rocks.grass==0 && rocks.trees==0);
}

struct TileObject {
    MeshRenderer mesh{{"models/fine.amesh"}};
    MeshLod lod{{"models/middle.amesh"},{"models/far.amesh"},10,30,1};
    Transform pose{};
    unsigned id() const { return 1; }
    const Transform& transform() const { return pose; }
    template<class T> const T* getComponent() const {
        if constexpr (std::is_same_v<T,MeshRenderer>) return &mesh;
        if constexpr (std::is_same_v<T,MeshLod>) return &lod;
        return nullptr;
    }
};
struct TileResources {
    bool ready{};
    unsigned requests{};
    mutable std::string loaded;
    bool requestDetail(const auto&) {
        ++requests;
        return ready;
    }
    template<class T> Result<Asset<T>> load(const auto& path) const {
        loaded=path;
        return fail("Stop at the resource boundary");
    }
};

void projection() {
    TileObject object;
    TileResources resources;
    GameMeshRenderer renderer;
    auto& t=object.pose;
    auto& lod=object.lod;
    const auto& base=object.mesh.model;
    auto select=[&] { return renderer.lodModel(lod,base,t); };
    MUST(renderer.begin(320,240,{},Camera3D{60},.1f,90));
    t.position={0,0,-15};
    CHECK(select()==&lod.medium);
    t.scale={-2,1,1};
    CHECK(select()==&base);
    t.scale={1,1,1};
    t.position={0,0,-45};
    CHECK(select()==&lod.distant);
    t.position={0,0,-92};
    CHECK(!select());
    t.position={0,0,-90.5f};
    CHECK(select());
    t.position={0,0,.5f};
    CHECK(select()==&base);
    t.position={0,0,5};
    CHECK(!select());
    t.position={8,0,-10};
    CHECK(select()); // centre outside the horizontal edge, sphere intersects
    t.position={34,0,-10};
    CHECK(!select());
    t.position={0,34,-10};
    CHECK(!select());
    MUST(Alpha::Engine::detail::drawGeometry(renderer,object,resources));
    CHECK(resources.loaded.empty() && !resources.requests);
    t.position={0,0,-15};
    MUST(renderer.begin(320,240,{},Camera3D{30}));
    CHECK(select()==&base);
    CHECK_ERROR(Alpha::Engine::detail::drawGeometry(renderer,object,resources));
    CHECK(resources.loaded==lod.distant.path && resources.requests==1);
    resources.ready=true;
    CHECK_ERROR(Alpha::Engine::detail::drawGeometry(renderer,object,resources));
    CHECK(resources.loaded==base.path && resources.requests==2);
    MUST(renderer.begin(320,240,{.rotation={0,180,0}},Camera3D{60}));
    CHECK(!select());
    t.position.z=15;
    CHECK(select()==&lod.medium);
    lod.radius=0;
    t.position.z=-15;
    CHECK(select()==&lod.medium); // legacy distance-only model
    lod.radius=-1;
    CHECK(!lod.valid());
}

struct Fixture {
    std::filesystem::path dir;
    Fixture() {
        for (unsigned n=0;n<64;++n) {
            dir=std::filesystem::temp_directory_path()/("alpha-terrain-"+std::to_string(std::random_device{}()));
            std::error_code ec;
            if (std::filesystem::create_directory(dir,ec)) return;
        }
        CHECK(false);
    }
    ~Fixture() {
        std::error_code ec;
        std::filesystem::remove_all(dir,ec);
    }
    void write(const TerrainBake& bake) {
        for (const auto& f:bake.files) {
            auto p=dir/f.path;
            std::filesystem::create_directories(p.parent_path());
            std::ofstream out(p,std::ios::binary);
            CHECK(out.write(f.bytes.data(),std::streamsize(f.bytes.size())));
        }
    }
};

void sceneBake() {
    Terrain t;
    t.grass=t.trees=0;
    t.originY=2;
    for (unsigned i=0;i<t.heights.size();++i) t.heights[i]=.25f*(i%(t.cells+1));
    auto bake=MUST(TerrainBake::build(t,"Tile"));
    Document scene{"Hill"};
    auto ids=MUST(TerrainScene::apply(scene,bake));
    CHECK(ids.size()==4 && scene.objects.size()==5 && scene.camera()>=0);
    SceneProject<LevelFormat> project{{scene}};
    MUST(project.validate());
    auto levels=scene.objects[0].modelLevels(scene.objects[0].components.front());
    CHECK(levels.radius==bake.objects[0].radius);
    CHECK(scene.objects[0].modelAt(Vec3{200,0,200})==bake.objects[0].distant);
    CHECK(scene.objects[0].bits("MeshCollider3D","twoSided",0)==1);
    Fixture files;
    auto source=WorldScene::capture(scene,false);
    CHECK_ERROR(TerrainScene::prepare(source,scene,files.dir));
    files.write(bake);
    MUST(TerrainScene::prepare(source,scene,files.dir));
    auto world=MUST(WorldBuilder::bake(source,{}));
    CHECK(world.managed==4 && world.walkable==32*32);
    CHECK(world.grid.maxLayers==1);
    for (int i=0;i<int(world.grid.heights.size());++i) {
        auto p=world.grid.position(world.grid.tile(i),false);
        float expected{};
        CHECK(t.ground(p.x,p.z,expected) && closeEnough(p.y,expected));
    }
    WorldFiles dependencies;
    MUST(dependencies.inspect(files.dir,scene));
    auto resources=dependencies.partition(world);
    CHECK(resources.assets.size()==bake.files.size() && !resources.external && resources.largestRam>0);
    auto optional = [&](const auto& path) {
        auto found = std::ranges::find(resources.assets, path, &WorldDependencies::Asset::path);
        CHECK(found != resources.assets.end());
        return found->detail;
    };
    CHECK(!optional(bake.objects[0].model)); // MeshCollider3D requires the full geometry.
    CHECK(optional(bake.objects[0].medium) && !optional(bake.objects[0].distant));
    CHECK(MUST(WorldBuilder::bake(source,WorldSettings{.slope=1})).walkable==0);
    CHECK(t.brush(TerrainTool::Paint,1,1,2,1,1));
    auto second=MUST(TerrainBake::build(t,"Repaint"));
    auto next=MUST(TerrainScene::apply(scene,second,ids));
    CHECK(next.size()==5 && ids[0]==next[0] && ids[1]==next[2] && scene.objects.size()==6);
    scene.objects.front().parent=next[1];
    CHECK_ERROR(TerrainScene::apply(scene,bake,next));
    CHECK(scene.objects.size()==6);
}
}

int main() {
    editing();
    geometry();
    vegetation();
    projection();
    sceneBake();
}
