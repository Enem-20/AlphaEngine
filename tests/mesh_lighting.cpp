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

unsigned sample(const Texture& image,unsigned x,unsigned y) {
    CHECK(x < image.width && y < image.height);
    const auto* p=image.pixels.data()+4*(x+image.width*y);
    return (unsigned(p[0])<<16) | (unsigned(p[1])<<8) | p[2];
}

Host host() {
    return {.nextResourceVersion=[](void*) noexcept {
        static std::uint64_t version{};
        return ++version;
    }};
}

void depth() {
    pbr::ShadowAtlas atlas;
    auto grid=pbr::ShadowGrid::layout(1,64);
    pbr::Caster mesh{pose,&triangle,11};
    pbr::ShadowProjection tile{{0,0,2},{0,0,-1},2,.1f,false};
    auto render=[&]{return atlas.prepare(host(),grid,{&tile,1},{&mesh,1});};
    auto first=MUST(render());
    CHECK(first->width==64 && first->height==64);
    CHECK(sample(*first,32,32)<0xffffff);
    CHECK(sample(*first,20,45)==0xffffff); // Inside the bounds but outside the triangle.
    CHECK(MUST(render()).version()==first.version());
    mesh.pose.position.x=3;
    auto moved=MUST(render());
    CHECK(moved.version()!=first.version() && sample(*moved,32,32)==0xffffff);
    CHECK(sample(*first,32,32)<0xffffff);
    mesh.pose=pose;
    tile.perspective=true;
    tile.extent=1;
    auto point=MUST(render());
    CHECK(sample(*point,32,32)<0xffffff);
    tile.forward={0,0,1};
    CHECK(sample(*MUST(render()),32,32)==0xffffff);
    static constexpr unsigned invalid[]{0,1,5};
    constexpr Model broken{vertices,invalid};
    ++mesh.version;
    mesh.geometry=&broken;
    CHECK_ERROR(render());
}

void cascades() {
    pbr::LightSet set;
    const auto ultra=RenderQuality::preset(RenderQuality::Preset::Ultra);
    CHECK(ultra.valid());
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
    CHECK_ERROR(set.add(pose,Light3D{.kind=Light3D::Point},ultra,camera,32,true));
    // Issue the same views through the host job API and the sequential fallback.
    // Different completion orders must produce exactly the same packed depths.
    const auto grid=pbr::ShadowGrid::layout(unsigned(set.maps().size()),128);
    pbr::ShadowAtlas parallel,serial;
    pbr::Caster mesh{pose,&triangle,11,{0,0,0},2};
    auto engine=host();
    std::size_t scheduled{};
    engine.jobs={&scheduled,[](void* state,std::size_t count,ParallelTask task,
                              void* context,std::size_t) noexcept -> Status {
        *static_cast<std::size_t*>(state)+=count;
        while (count) task(context,--count);
        return {};
    },4};
    const auto result=MUST(parallel.prepare(engine,grid,set.maps(),{&mesh,1}));
    CHECK(scheduled==set.maps().size());
    const auto single=MUST(serial.prepare(host(),grid,set.maps(),{&mesh,1}));
    CHECK(std::ranges::equal(single->pixels,result->pixels));
    CHECK(MUST(parallel.prepare(engine,grid,set.maps(),{&mesh,1})).version()==result.version());
    CHECK(scheduled==set.maps().size());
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
    const auto high=RenderQuality::preset(RenderQuality::Preset::High);
    MUST(lighting.finish(scene,host(),high,each));
    CHECK(item.shader && item.shader->words.size()==pbr::words);
    CHECK(item.shader->program->extended && item.shader->program->samplerCount==2);
    CHECK(item.shader->textures[0]->get()->width==high.shadowSize*2);
    CHECK(item.color[3]==.25f);
    auto* previous=item.shader;
    lighting.clear();
    CHECK(previous->textures[0]->get()->height==high.shadowSize);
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
    cascades();
    draws();
    environment();
}
