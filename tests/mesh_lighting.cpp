#include "Check.hpp"
#include "../src/modules/renderer/MeshLighting.hpp"

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

namespace {
constexpr ModelVertex vertices[]{{-1,-1,0}, {1,-1,0}, {0,1,0}};
constexpr unsigned indices[]{0,1,2};
constexpr Model triangle{vertices,indices};
constexpr Transform pose{};
constexpr Vec3 camera{0,0,4};


Host host() {
    return {.nextResourceVersion=[](void*) noexcept {
        static std::uint64_t version{};
        return ++version;
    }};
}

void depth() {
    pbr::ShadowAtlas atlas;
    auto grid=pbr::ShadowGrid::layout(2,64);
    auto model=MUST(Asset<Model>::take({Model::assetType,sizeof(Model),alignof(Model),&triangle,11}));
    pbr::Caster mesh{pose,&model,{0,0,0},1.5f};
    pbr::ShadowProjection maps[]{{{0,0,2},{0,0,-1},2,.1f,false},{{10,0,2},{0,0,-1},2,.1f,false}};
    auto render=[&]{return atlas.prepare(host(),grid,maps,{&mesh,1});};
    auto first=MUST(render());
    CHECK(first->side==64 && first->tiles.size()==2 && first->models.size()==1);
    CHECK(first->tiles[0].draws.size()==1 && first->tiles[1].draws.empty());
    const auto& draw=first->tiles[0].draws[0];
    CHECK(draw.modelIndex==0 && draw.rowDepth[3]==.7f && draw.rowW[3]==1);
    CHECK(MUST(render())==first);

    mesh.pose.position.x=mesh.center.x=1;
    auto moved=MUST(render());
    CHECK(moved->id==first->id);
    CHECK(moved->tiles[0].version!=first->tiles[0].version);
    CHECK(moved->tiles[1].version==first->tiles[1].version);
    CHECK(draw.rowX[3]==0 && moved->tiles[0].draws[0].rowX[3]==-.5f);
    mesh.pose.position.x=mesh.center.x=10;
    auto crossed=MUST(render());
    CHECK(crossed->tiles[0].draws.empty() && crossed->tiles[1].draws.size()==1);
    for (auto i:{0,1}) CHECK(crossed->tiles[i].version!=moved->tiles[i].version);
    maps[1].perspective=true;
    auto point=MUST(render());
    CHECK(point->tiles[1].draws[0].rowW[3]==2 && point->tiles[1].draws[0].rowDepth[3]==.2f);
    maps[1].forward={0,0,1};
    CHECK(MUST(render())->tiles[1].draws.empty());
    maps[1].forward={0,0,-1};
    static constexpr unsigned invalid[]{0,1,5};
    static constexpr Model broken{vertices,invalid};
    model=MUST(Asset<Model>::take({Model::assetType,sizeof(Model),alignof(Model),&broken,12}));
    CHECK_ERROR(render());
    CHECK(first->models[0].get()==&triangle);
    CHECK(!MUST(atlas.prepare(host(),{}, {},{})));
}

void clusters() {
    pbr::LightSet set;
    for (unsigned i=0;i<8;++i)
        MUST(set.add(Transform{.position={100,0,0}},Light3D{.kind=Light3D::Point}, {},camera,32,false));
    CHECK(set.clustered().empty());
    MUST(set.add(pose,Light3D{.kind=Light3D::Spot,.range=1}, {},camera,32,false));
    MUST(set.add(pose,Light3D{}, {},camera,32,false));
    CHECK(set.clustered().size()==10);
    pbr::LightVolume volume;
    volume.include({},6);
    pbr::LightGrid grid;
    pbr::LightRecord header{};
    auto table=MUST(grid.prepare(host(),volume,set.clustered(),header));
    auto load=[&](unsigned i){
        auto p=table->pixels.subspan(i*4,4);
        return p[0]|(unsigned(p[1])<<8)|(unsigned(p[2])<<16)|(unsigned(p[3])<<24);
    };
    CHECK(header[0][3]==12 && header[1][3]==12 && header[2][3]==12);
    CHECK(load(1)-load(0)==1); // Only the directional light reaches this corner.
    const unsigned center=6+12*(6+12*6);
    CHECK(load(center+1)-load(center)==2);
    CHECK(std::bit_cast<float>(load(load(load(center))+3))==float(Light3D::Spot));
    CHECK(MUST(grid.prepare(host(),volume,set.clustered(),header)).version()==table.version());
    volume.include({100,0,0},1);
    CHECK(MUST(grid.prepare(host(),volume,set.clustered(),header)).version()!=table.version());
    CHECK_ERROR(grid.prepare(host(),{},set.clustered(),header));
}

void cascades() {
    pbr::LightSet set;
    const auto ultra=RenderQuality::preset(RenderQuality::Preset::Ultra);
    CHECK(ultra.valid() && ultra.cameraDepth() && ultra.screenReflections > 0 && ultra.hdr());
    CHECK(!RenderQuality{}.grade() && !RenderQuality{}.cameraDepth());
    CHECK(!RenderQuality{.volumeDensity=-1}.valid());
    CHECK(!RenderQuality{.volumeAnisotropy=1}.valid());
    CHECK(!RenderQuality{.contrast=5}.valid());
    CHECK(!RenderQuality{.aoRadius=0}.valid());
    CHECK(!RenderQuality{.aoBias=1}.valid());
    CHECK(!RenderQuality{.screenReflections=1.1f}.valid());
    auto invalid=ultra;
    invalid.cascades=0;
    CHECK(!invalid.valid());
    CHECK_ERROR(pbr::LightSet{}.add(pose,Light3D{},invalid,camera,32,true));
    invalid=ultra;
    invalid.shadowSize=1023;
    CHECK(!invalid.valid());
    MUST(set.add(pose,Light3D{},ultra,camera,32,true));
    CHECK(set.maps().size()==4 && !set.maps()[0].perspective);
    CHECK(set.maps()[0].extent==4 && set.maps()[3].extent==32);
    MUST(set.add(pose,Light3D{.kind=Light3D::Spot},ultra,camera,32,true));
    CHECK(set.maps().size()==5 && set.maps()[4].perspective);
    MUST(set.add(pose,Light3D{.kind=Light3D::Point},ultra,camera,32,true));
    CHECK(set.maps().size()==11 && set.maps()[5].forward.x==1 && set.maps()[10].forward.z==-1);
    MUST(set.add(pose,Light3D{.kind=Light3D::Point},ultra,camera,32,true));
    CHECK(set.maps().size()==11 && set.data.lights[3][3][3]==0);
    const auto max=pbr::ShadowGrid::layout(16,2048);
    CHECK(max.side*max.columns<=4096 && max.side*max.rows<=4096);
}

struct Lamp {
    std::uint64_t id{17};
    const Transform* transform=&pose;
    Light3D light{};
    ComponentReader components{this,[](const void* p,const char* type) noexcept {
        if (!std::strcmp(type,Light3D::type)) return ComponentView{&static_cast<const Lamp*>(p)->light};
        return ComponentView{};
    },1};
    template<class T> const T* get() const { return nullptr; }
};

void draws() {
    MeshLighting lighting(1);
    Lamp sun;
    lighting.collect(0,sun,false);
    Snapshot scene(1);
    MeshBounds bounds;
    bounds.update(triangle);
    auto model=MUST(Asset<Model>::take({Model::assetType,sizeof(Model),alignof(Model),&triangle,1}));
    MeshDraw mesh{&model};
    Quad item{.id=2,.color={1,.5f,0,.25f},.mesh=&mesh};
    auto each=[&](auto visit) { visit(0,item,pose,bounds,triangle,camera); };
    MUST(lighting.prepare(1,[](unsigned){return ~0u;},[&](auto visit){visit(0,item,pose,bounds);}));
    MUST(lighting.finish(scene,host(),RenderQuality{},each));
    CHECK(!item.shader && scene.shaders.empty());
    auto high=RenderQuality::preset(RenderQuality::Preset::High);
    high.volumeDensity=.15f;
    high.volumeAnisotropy=.2f;
    high.screenReflections=.8f;
    MUST(lighting.finish(scene,host(),high,each));
    CHECK(item.shader && item.shader->words.size()==pbr::words);
    auto setting = [&](unsigned row) { return std::bit_cast<float>(item.shader->words[row*4+3]); };
    CHECK(setting(6)==.15f && setting(7)==.2f);
    CHECK(setting(8)==high.volumeDistance && setting(9)==0.f); // Preserve blended alpha.
    CHECK(item.shader->program->extended && item.shader->program->samplerCount==2);
    CHECK(item.shader->shadows && item.shader->shadows->columns==2);
    CHECK(item.color[3]==.25f);
    auto* previous=item.shader;
    lighting.clear();
    CHECK(previous->shadows->side==high.shadowSize);
    lighting.collect(0,sun,false);
    MUST(lighting.prepare(1,[](unsigned){return ~0u;},[&](auto visit){visit(0,item,pose,bounds);}));
    MUST(lighting.finish(scene,host(),high,each));
    CHECK(item.shader==previous && scene.shaders.size()==1); // Keep existing custom programs.

    auto next=[&](unsigned color) {
        lighting.clear();
        sun.light.color=color;
        lighting.collect(0,sun,false);
        item.shader=nullptr;
        MUST(lighting.prepare(1,[](unsigned){return ~0u;},[](auto){ CHECK(false); },true));
        MUST(lighting.finish(scene,host(),high,each));
    };
    next(0x0000ff);
    CHECK(item.shader!=previous && scene.shaders.size()==2);
    CHECK(previous->words[22*4]!=item.shader->words[22*4]);
    const auto* data=item.shader->words.data();
    scene.shaders.clear();
    next(0xff0000);
    CHECK(data==item.shader->words.data()); // A released snapshot permits buffer reuse.
}

void stableBudgets() {
    MeshLighting lighting(2);
    Lamp lamps[3];
    Transform poses[3]{};
    for (unsigned i=0;i<3;++i) {
        lamps[i].id=i+1;
        lamps[i].light.kind=Light3D::Point;
        poses[i].position={float(i),0,2};
        lamps[i].transform=&poses[i];
    }
    Snapshot scene(2);
    MeshBounds bounds;
    bounds.update(triangle);
    auto model=MUST(Asset<Model>::take({Model::assetType,sizeof(Model),alignof(Model),&triangle,1}));
    MeshDraw mesh{&model};
    Quad item{.id=5,.mesh=&mesh};
    auto render=[&](unsigned offset) {
        lighting.clear();
        for (unsigned i=0;i<3;++i) lighting.collect((i+offset)%2,lamps[i],false);
        item.shader=nullptr;
        MUST(lighting.prepare(1,[](unsigned){return ~0u;},[](auto){CHECK(false);},true));
        MUST(lighting.finish(scene,host(),RenderQuality::preset(RenderQuality::Preset::High),
            [&](auto visit){visit(0,item,pose,bounds,triangle,camera);}));
        CHECK(item.shader && item.shader->shadows && item.shader->shadows->tiles.size()==12);
        return item.shader;
    };
    auto* a=render(0);
    auto* b=render(1);
    CHECK(a->shadows==b->shadows && std::ranges::equal(a->words,b->words));
}

void environment() {
    std::uint8_t pixels[24]{};
    Texture strip{6,1,pixels};
    auto source=host();
    source.context=&strip;
    source.loadAsset=[](void* p,const char*,const char*,AssetView* out,char*,std::size_t) noexcept {
        *out={Texture::assetType,sizeof(Texture),alignof(Texture),p,2};
        return true;
    };
    RenderQuality quality{.environment="sky.png"};
    pbr::Environment sky;
    MUST(sky.load(source.resources(),quality));
    CHECK(sky.columns==6 && sky.rows==1);
    strip.width=3;
    strip.height=2;
    MUST(sky.load(source.resources(),quality));
    CHECK(sky.columns==3 && sky.rows==2);
    strip.width=2;
    strip.height=2;
    CHECK_ERROR(sky.load(source.resources(),quality));
}
}

int main() {
    depth();
    clusters();
    cascades();
    draws();
    stableBudgets();
    environment();
}
