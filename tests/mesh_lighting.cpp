#include "Check.hpp"
#include "NoAllocations.hpp"
#include <Alpha/Engine/LightBaker3D.hpp>
#include "../src/modules/renderer/MeshLighting.hpp"

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

namespace {
constexpr ModelVertex vertices[]{{-1,-1,0}, {1,-1,0}, {0,1,0}};
constexpr unsigned indices[]{0,1,2};
constexpr Model triangle{vertices,indices};
constexpr Transform pose{};
constexpr Vec3 camera{0,0,4};


std::uint64_t nextVersion() {
    static std::uint64_t version{};
    return ++version;
}

Host host() {
    return {.nextResourceVersion=[](void*) noexcept {
        return nextVersion();
    }};
}

void depth() {
    pbr::ShadowAtlas atlas;
    auto grid=pbr::ShadowGrid::layout(2,64);
    auto model=MUST(Asset<Model>::take({Model::assetType,sizeof(Model),alignof(Model),&triangle,11}));
    pbr::Caster mesh{pose,&model,{0,0,0},1.5f};
    pbr::ShadowProjection maps[]{{{0,0,2},{0,0,-1},2,.1f,false},{{10,0,2},{0,0,-1},2,.1f,false}};
    auto render=[&]{return atlas.prepare(nextVersion,grid,maps,{&mesh,1});};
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
    CHECK(!MUST(atlas.prepare(nextVersion,{}, {},{})));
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
    auto table=MUST(grid.prepare(nextVersion,volume,set.clustered(),header));
    auto load=[&](unsigned i){
        auto p=table->pixels.subspan(i*4,4);
        return p[0]|(unsigned(p[1])<<8)|(unsigned(p[2])<<16)|(unsigned(p[3])<<24);
    };
    CHECK(header[0][3]==12 && header[1][3]==12 && header[2][3]==12);
    CHECK(load(1)-load(0)==1); // Only the directional light reaches this corner.
    const unsigned center=6+12*(6+12*6);
    CHECK(load(center+1)-load(center)==2);
    CHECK(std::bit_cast<float>(load(load(load(center))+3))==float(Light3D::Spot));
    CHECK(MUST(grid.prepare(nextVersion,volume,set.clustered(),header)).version()==table.version());
    volume.include({100,0,0},1);
    CHECK(MUST(grid.prepare(nextVersion,volume,set.clustered(),header)).version()!=table.version());
    CHECK_ERROR(grid.prepare(nextVersion,{},set.clustered(),header));
}

void masks() {
    const std::uint8_t bytes[]{255,255,255,128};
    Texture rgba{1,1,bytes};
    auto image=[&](unsigned version) {
        return MUST(Asset<Texture>::take({Texture::assetType,sizeof(Texture),alignof(Texture),&rgba,version}));
    };
    auto texture=image(17);
    auto model=MUST(Asset<Model>::take({Model::assetType,sizeof(Model),alignof(Model),&triangle,12}));
    Quad quad{.color={1,1,1,1},.texture=&texture};
    pbr::Caster mesh{pose,&model,{0,0,0},1.5f,5,&quad,.5f};
    pbr::ShadowProjection maps[]{{{0,0,2},{0,0,-1},2,.1f,false},{{10,0,2},{0,0,-1},2,.1f,false},
                                 {{0,0,2},{0,0,-1},4,.1f,false}};
    pbr::ShadowAtlas atlas;
    auto render=[&] { return MUST(atlas.prepare(nextVersion,pbr::ShadowGrid::layout(3,64),maps,{&mesh,1})); };
    const auto first=render();
    CHECK(first->masks.size()==1 && first->tiles[0].draws[0].mask==1 && first->tiles[2].draws[0].mask==1);
    auto previous=first;
    auto changed=[&] {
        auto current=render();
        CHECK(current==render());
        CHECK(current->tiles[0].version!=previous->tiles[0].version);
        CHECK(current->tiles[1].version==previous->tiles[1].version);
        CHECK(current->tiles[2].version!=previous->tiles[2].version);
        previous=current;
    };
    quad.color[0]=.25f;
    CHECK(render()==first); // RGB is immaterial for depth.
    quad.color[3]=.75f;
    changed();
    quad.filter=MaterialFilter::Nearest;
    changed();
    quad.uv[2]=-1;
    changed();
    mesh.cutoff=.25f;
    changed();
    texture=image(18);
    changed();
    CHECK(first->masks[0].texture.version()==17 && previous->masks[0].texture.version()==18);
    mesh.masked=nullptr;
    changed();
    CHECK(previous->masks.empty() && previous->tiles[0].draws[0].mask==0);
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

void lightmaps() {
    Lighting3D lights;
    CHECK(lights.add({.rotation={0,180,0}},Light3D{.intensity=3,.baked=true}));
    // A non-static lamp must stay out of both the chart and the reflected light.
    CHECK(lights.add({},Light3D{.color=0xff0000,.intensity=4}));
    LightmapPlane3D planes[]{{.receiver=19},{.receiver=7,
        .plane={.position={0,0,1},.rotation={0,180,0}},.albedo={0,1,0}}};
    LightBaker3D baker(lights);
    auto bake=MUST(baker.bake(planes,{.resolution=5,.patches=1}));
    auto image=bake.field->atlas();
    auto map=bake.field->find(19);
    CHECK(image.width==10 && image.height==5 && map && !bake.field->find(123));
    CHECK(bake.field->find(7)->range>2.99f);
    auto center=image.pixels.subspan(4*(2+10*2),3);
    CHECK(center[0]==0 && center[1]==255 && center[2]==0 && map->range>.5f);
    CHECK(image.pixels[1]<center[1]); // Angular falloff within one chart.
    const auto direct=MUST(baker.bake(planes,{.resolution=5,.bounce=0}));
    CHECK(direct.field->atlas().pixels[4*22+1]==0);
    CHECK(lights.occluder(8,Transform{.position={0,0,.5f},.scale={1,1,.1f}}));
    lights.prepareShadows();
    auto blocked=MUST(baker.bake(planes,{.resolution=5,.patches=1}));
    CHECK(blocked.field->atlas().pixels[4*22+1]==0);

    pbr::BakedView view;
    MUST(view.prepare(nextVersion,&bake));
    auto retained=view.atlas();
    const auto version=retained.version();
    bake.intensity=.25f;
    MUST(view.prepare(nextVersion,&bake));
    CHECK(version==view.atlas().version());
    pbr::Parameters p{};
    view.write(p,19,{});
    CHECK(p.finish[3]==3 && p.baked[5][0]==map->range*.25f && p.baked[3][2]==5);
    MUST(view.prepare(nextVersion,&blocked));
    CHECK(view.atlas().version()!=version);
    bake.field.reset();
    CHECK(retained->pixels[4*22+1]==255 && view.atlas()->pixels[4*22+1]==0);
    blocked.intensity=-1;
    CHECK_ERROR(view.prepare(nextVersion,&blocked));
    MUST(view.prepare(nextVersion,nullptr));
    CHECK(!view && !view.atlas());
    CHECK_ERROR(baker.bake({}));
    CHECK_ERROR(baker.bake(planes,{.resolution=0}));
    CHECK_ERROR(baker.bake(planes,{.bounce=-.5f}));
    planes[0].receiver=7;
    CHECK_ERROR(baker.bake(planes));
    planes[0].receiver=19;
    planes[0].plane.scale.x=0;
    CHECK_ERROR(baker.bake(planes));
}

void lightProbes() {
    Lighting3D lights;
    CHECK(lights.add({.position={0,0,2}},Light3D{.kind=Light3D::Point,.color=0x0000ff,
                                                .intensity=9,.range=5,.baked=true}));
    LightBaker3D baker(lights);
    const auto bake=MUST(baker.bake({},{.probes={{0,0,0},{1,1,1},2,2,2}}));
    LightField3D::Probe center{},corner{};
    CHECK(bake.field->sample({.5f,.5f,.5f},center));
    float average=0;
    for (unsigned i=0;i<8;++i) {
        Vec3 at{float(i&1),float(i>>1&1),float(i>>2)};
        CHECK(bake.field->sample(at,corner));
        const auto direct=lights.staticIrradiance(0,at,{0,0,1});
        CHECK(std::abs(corner[4].z-direct.z)<.0001f);
        average+=direct.z*.125f;
    }
    CHECK(std::abs(center[4].z-average)<.0001f && center[4].z>0 && center[5].z==0);
    CHECK(!bake.field->sample({1.001f,0,0},corner));
    CHECK(!bake.field->sample({NAN,0,0},corner));
    pbr::BakedView view;
    MUST(view.prepare(nextVersion,&bake));
    CHECK(view && !view.atlas());
    pbr::Parameters p{};
    view.write(p,1,{.5f,.5f,.5f});
    CHECK(p.finish[3]==2 && p.baked[4][2]==center[4].z);
    CHECK_ERROR(baker.bake({},{.probes={{0,0,0},{0,1,1},2,2,2}}));
    CHECK_ERROR(baker.bake({},{.probes={{0,0,0},{1,1,1},256,256,256}}));
}

void skinnedFrames() {
    ShaderProgram imported;
    imported.vertex.spirv={1};
    imported.fields={{"skinRows",ShaderKind::Vec4,0,6,4}};
    imported.wordCount=imported.uniformWords=24;
    imported.attributes={{"joints",3,4},{"weights",4,4}};
    CHECK(!pbr::skinJoints(imported)); // Existing custom shader.
    imported.attributes[0].name="alphaSkinJoints";
    CHECK(pbr::skinJoints(imported)==2);
    imported.geometry.spirv={1};
    CHECK(!pbr::skinJoints(imported));
    imported.geometry.spirv.clear();
    CHECK(!pbr::skinFits({.words=pbr::words+23},24));
    CHECK(!pbr::skinFits({.vertexWords=23},24));
    CHECK(pbr::skinFits({.words=pbr::words+24,.vertexWords=24},24));
    float weights[]{0,1,0,0,.75f,.25f,0,0};
    CHECK(pbr::validSkin(weights,2));
    for (float invalid:{2.f,-1.f,.5f,NAN}) {
        weights[3]=invalid;
        CHECK(!pbr::validSkin(weights,2));
    }
    weights[3]=0;
    weights[4]=.5f;
    CHECK(!pbr::validSkin(weights,2));
    weights[4]=.75f;
    auto stream=std::make_shared<VertexStream>();
    stream->version=77;
    stream->stride=8;
    stream->widths={4,4};
    stream->skinJoints=2;
    for (auto v:vertices) stream->data.insert(stream->data.end(),std::begin(weights),std::end(weights));
    std::shared_ptr<const VertexStream> owner=stream;
    auto palette=std::bit_cast<std::array<std::uint32_t,24>>(std::array<float,24>{
        1,0,0,0, 0,1,0,0, 0,0,1,0, 1,0,0,2, 0,1,0,0, 0,0,1,0});
    ShaderDraw input{&imported,palette,{},nullptr,&owner};
    Vec3 center{},half{1,1,0};
    CHECK(pbr::skinBounds(palette,center,half));
    CHECK(center.x==1 && half.x>=2 && half.y>=1);
    CHECK(!pbr::skinBounds(std::span(palette).first(20),center,half));
    palette[3]=std::bit_cast<unsigned>(INFINITY);
    CHECK(!pbr::skinBounds(palette,center,half));
    palette[3]=0;
    auto model=MUST(Asset<Model>::take({Model::assetType,sizeof(Model),alignof(Model),&triangle,1}));
    MeshBounds bounds;
    bounds.update(triangle);
    MeshDraw mesh{.model=&model,.minimumAspect=INFINITY,.stream=owner.get()};
    Quad quad{.id=2,.color={1,1,1,1},.mesh=&mesh};
    struct Sun { unsigned mask{1}; Transform pose; Light3D value; } sun;
    struct Probe { unsigned mask; Transform pose; ReflectionProbe3D value; };
    struct Sources { Sun* lamps[1]; std::array<Probe*,0> probes; } sources{{&sun}};
    pbr::Pass pass;
    pbr::Programs programs;
    pbr::BakedView view;
    auto quality=RenderQuality::preset(RenderQuality::Preset::Balanced);
    std::shared_ptr<ShaderPacket> packet;
    auto render=[&] {
        packet.reset();
        pass.clear();
        quad.shader=&input;
        pass.record(quad,pose,bounds,camera,{.alphaCutoff=128});
        MUST(pass.publish(nextVersion,quality,{},sources,1,programs,view,
                          [&](std::shared_ptr<ShaderPacket> frame){packet=std::move(frame);}));
        CHECK(packet && quad.shader==packet->draws.data() && quad.shader!=&input);
        CHECK(quad.shader->program->path=="AlphaEngine/MeshPbrCutoutSkin2");
        CHECK(quad.shader->program->attributes==imported.attributes);
        CHECK(quad.shader->words.size()==pbr::words+24);
        CHECK(std::ranges::equal(quad.shader->words.subspan(pbr::words),palette));
        CHECK(quad.shader->shadows && quad.shader->shadows->skins.size()==1);
        CHECK(quad.shader->shadows->skins[0].stream==owner);
        CHECK(quad.shader->shadows->tiles[0].draws[0].skin==1);
    };
    render();
    auto first=packet->shadows;
    test::withoutAllocations([&] {
        for (unsigned i=0;i<32;++i) {
            render();
            CHECK(packet->shadows==first);
        }
    });
    auto held=packet;
    palette[15]=std::bit_cast<unsigned>(1.5f);
    render();
    CHECK(first->tiles[0].version!=packet->shadows->tiles[0].version);
    CHECK(first->skins[0].rows[15]==2 && packet->shadows->skins[0].rows[15]==1.5f);
    CHECK(held->words[pbr::words+15]==std::bit_cast<unsigned>(2.f));
    auto previous=packet->shadows;
    auto replacement=std::make_shared<VertexStream>(*stream);
    replacement->version=78;
    owner=replacement;
    mesh.stream=owner.get();
    render();
    CHECK(previous->tiles[0].version!=packet->shadows->tiles[0].version);
    CHECK(held->shadows->skins[0].stream==stream);
    CHECK(!pbr::makeProgram(nextVersion(),false,false,false,257));
}

void bakedFrames() {
    struct Sun { unsigned mask{1}; Transform pose; Light3D value{.baked=true}; } sun;
    struct Probe { unsigned mask; Transform pose; ReflectionProbe3D value; };
    struct Sources { Sun* lamps[1]; std::array<Probe*,0> probes; } sources{{&sun}};
    auto model=MUST(Asset<Model>::take({Model::assetType,sizeof(Model),alignof(Model),&triangle,1}));
    MeshBounds bounds;
    bounds.update(triangle);
    MeshDraw mesh{&model};
    Quad quad{.id=1,.mesh=&mesh};
    std::shared_ptr<ShaderPacket> packet;
    pbr::Pass pass;
    pbr::Programs programs;
    pbr::BakedView view;
    auto quality=RenderQuality::preset(RenderQuality::Preset::Balanced);
    std::uint64_t version=1;
    auto next=[&]{return ++version;};
    auto render=[&](bool baked,unsigned char cutoff=0) {
        packet.reset();
        pass.clear();
        quad.shader=nullptr;
        pass.record(quad,pose,bounds,camera,{.baked=baked,.alphaCutoff=cutoff});
        MUST(pass.publish(next,quality,{},sources,1,programs,view,
                          [&](std::shared_ptr<ShaderPacket> frame) { packet=std::move(frame); }));
        CHECK(packet && packet->draws.size()==1 && quad.shader==packet->draws.data());
    };
    render(true);
    CHECK(!quad.shader->shadows); // Every receiver already stores the sun.
    quality.volumeDensity=.5f;
    render(true);
    CHECK(quad.shader->shadows); // In-scattering needs direct shadow samples.
    quality.volumeDensity=0;
    render(false);
    CHECK(quad.shader->shadows);

    Lighting3D lights;
    CHECK(lights.add(sun.pose,sun.value));
    LightmapPlane3D plane{.receiver=1};
    auto field=MUST(LightBaker3D(lights).bake({&plane,1},{.resolution=4}));
    MUST(view.prepare(next,&field));
    render(false);
    const auto before=version;
    const auto words=quad.shader->words.data();
    const auto textures=quad.shader->textures.data();
    const auto image=quad.shader->textures.back()->get();
    const auto shadow=quad.shader->shadows;
    CHECK(quad.shader->textures.size()==3 && image->width==4);
    test::withoutAllocations([&] {
        for (unsigned i=0;i<120;++i) {
            MUST(view.prepare(next,&field));
            render(false);
            CHECK(before==version && words==quad.shader->words.data() && textures==quad.shader->textures.data());
            CHECK(image==quad.shader->textures.back()->get() && shadow==quad.shader->shadows);
        }
    });

    // A captured cutout must retain its variant even after the program cache is cleared.
    render(false,128);
    auto captured=packet;
    std::weak_ptr<const ShaderProgram> variant=MUST(programs.get(next,false,true,true));
    CHECK(captured->draws.front().program==variant.lock().get());
    render(false);
    programs={};
    CHECK(packet!=captured && quad.shader->program==packet->program.get());
    CHECK(!variant.expired() && captured->draws.front().program==variant.lock().get());
    captured.reset();
    CHECK(variant.expired());
}
}

int main() {
    depth();
    masks();
    clusters();
    cascades();
    draws();
    stableBudgets();
    environment();
    lightmaps();
    lightProbes();
    skinnedFrames();
    bakedFrames();
}
