#include "Check.hpp"
#include <Alpha/Engine/Lighting3D.hpp>

using namespace Alpha::Engine;

namespace {
constexpr Vec3 eye{0,0,5}, front{0,0,1};

Transform at(float x, float y, float z) {
    Transform t;
    t.position = {x,y,z};
    return t;
}
unsigned sample(const Lighting3D& scene, Vec3 p = {}, const Surface3D& material = {}) {
    return scene.shade(1, {}, eye, material).sample(p, front, 0x606060);
}

void sources() {
    Lighting3D scene;
    const auto dark = sample(scene);
    CHECK(!scene.active() && !scene.castsShadows());
    CHECK(scene.add({}, Light3D{.color=0xff0000}));
    const auto lit = sample(scene);
    CHECK((lit >> 16) > (dark >> 16) && (lit & 0xffff) == (dark & 0xffff));
    CHECK(scene.shade(1,{},eye).sample({}, {0,0,-1}, 0x606060) == dark);
    CHECK(scene.active() && scene.castsShadows());
    scene.clear();
    CHECK(scene.add(at(0,0,1),Light3D{.kind=Light3D::Point, .range=3, .shadows=false}));
    CHECK(sample(scene) > sample(scene,{0,0,-1}) && sample(scene,{0,0,-1}) > dark);
    CHECK(sample(scene,{0,0,-2}) == dark && !scene.castsShadows());
    scene.clear();
    CHECK(scene.add(at(0,0,2),Light3D{.kind=Light3D::Spot, .intensity=4, .innerAngle=10, .outerAngle=30}));
    CHECK(sample(scene) > sample(scene,{.7f,0,0}) && sample(scene,{.7f,0,0}) > dark);
    CHECK(sample(scene,{1.5f,0,0}) == dark);
    scene.clear();
    auto t = at(0,0,2);
    t.rotation.y = 180;
    CHECK(scene.add(t,Light3D{.kind=Light3D::Spot}));
    CHECK(sample(scene) == dark);
}

void shadows() {
    Lighting3D scene;
    const auto dark = sample(scene);
    CHECK(scene.add(at(0,0,2),Light3D{.kind=Light3D::Point}));
    const auto lit = sample(scene);
    CHECK(lit > dark);
    CHECK(scene.occluder(1,at(0,0,1)) && scene.occluder(2,at(0,0,3)));
    CHECK(scene.occluder(3,at(0,0,-1)));
    CHECK(sample(scene) == lit); // Self, past the light and behind the receiver.
    auto caster = at(1,0,1);
    caster.rotation.z = 90;
    CHECK(scene.occluder(4,caster,{.25f,1.25f,.25f}));
    CHECK(sample(scene) == dark);
    CHECK(sample(scene,{},Surface3D{.receiveShadows=false}) == lit);
    scene.clear();
    CHECK(scene.add(at(0,0,2),Light3D{.kind=Light3D::Point}));
    CHECK(sample(scene) == lit);
}

#if !ALPHA_PS1
void indexedShadows() {
    using namespace Alpha::Engine::light3d;
    Shadows occluders;
    auto collect = [](Shadows& occluders, int pass, unsigned count) {
        occluders.clear();
        for (unsigned i = 0; i < count; ++i) {
            auto pose = at(float(i % 16) - 8, float(i / 16) - 5, float(i % 5) + 1);
            pose.rotation = {float(i * 7), float(i * 3), float(i)};
            pose.scale = {-.8f, .7f, .25f};
            if (pass == 2 && i == 0) pose.position = {30, 0, 1};
            CHECK(occluders.insert(i + 1, pose, {.5f,.5f,.5f}, {.1f,0,0}));
        }
    };
    for (int pass = 0; pass < 4; ++pass) {
        Shadows linear;
        collect(occluders, pass, pass == 3 ? 3 : 160);
        collect(linear, pass, pass == 3 ? 3 : 160);
        if (pass == 2) CHECK(occluders.blocked(0, {30,0,0}, {{0,0,1},2,{}}));
        occluders.prepare();
        const auto snapshot = occluders;
        for (int i = 0; i < 1024; ++i) {
            Vec3 start{(i % 32 - 16)*.6f, (i / 32 - 16)*.4f, 0};
            Ray ray{unit({float((i % 5) - 2), 0, 3}), i % 2 ? 1e30f : 3.f, {}};
            const auto id = unsigned(i % 161);
            CHECK(snapshot.blocked(id,start,ray) == linear.blocked(id,start,ray));
        }
        CHECK(snapshot.blocked(0, {30,0,0}, {{0,0,1},2,{}}) == (pass == 2));
        CHECK(!snapshot.blocked(1, {30,0,0}, {{0,0,1},2,{}}));
    }
}
#endif

void baking() {
    Lighting3D scene;
    CHECK(scene.add({},Light3D{.color=0xff0000, .baked=true}));
    CHECK(scene.add({},Light3D{.color=0x00ff00}));
    Surface3D surface;
    scene.bake(1,{},surface);
    CHECK(surface.baked && surface.bakePZ == 0xff0000 && !surface.bakeNZ);
    const auto both = sample(scene,{},surface);
    scene.clear();
    const auto bakedOnly = sample(scene,{},surface);
    CHECK((both >> 16) == (bakedOnly >> 16)); // Static sources are not counted twice.
    CHECK((both & 0xff00) > (bakedOnly & 0xff00));
    CHECK((bakedOnly >> 16) > (sample(scene) >> 16));
    CHECK(scene.add({},Light3D{.baked=true}));
    CHECK(scene.occluder(2,at(0,0,2)));
    scene.bake(1,{},surface);
    CHECK(!surface.bakePZ);
}

void response() {
    Lighting3D scene;
    CHECK(scene.add({}, ReflectionProbe3D{.sky=0xff0000,.ground=0x0000ff,.range=5}));
    const Surface3D metal{.metallic=1,.roughness=0};
    auto shade = scene.shade(1,{},eye,metal);
    const auto red = shade.sample({}, {0,1,1}, 0x808080);
    const auto blue = shade.sample({}, {0,-1,1}, 0x808080);
    CHECK((red >> 16) > (blue >> 16) && (red & 255) < (blue & 255));
    CHECK(sample(scene,{10,0,0},metal) == sample(Lighting3D{}));
    CHECK(sample(scene,{},metal) > sample(scene,{},Surface3D{.metallic=1,.reflection=0}));
    CHECK(shade(Vec3{0,0,0}, Vec3{1,0,0}, Vec3{0,1,0}, 0x606060) != 0);
    scene.clear();
    CHECK(scene.add({},Light3D{.intensity=.1f}));
#if !ALPHA_PS1
    CHECK(sample(scene,{},metal) > sample(scene,{},Surface3D{.metallic=1,.roughness=1}));
#endif
}

void primitiveSamples() {
    Lighting3D lights;
    CHECK(lights.add(at(1,2,4),Light3D{.kind=Light3D::Point,.intensity=12}));
    constexpr Vec3 a{-.5f,-.5f,.5f}, b{.5f,-.5f,.5f}, c{.5f,.5f,.5f};
    constexpr Vec3 centre{1.f/6.f,-1.f/6.f,.5f};
    for (float scale : {-2.f,0.f,2.f}) {
        for (float angle : {0.f, 35.f}) {
            Transform pose{.rotation={0,angle,0},.scale={scale,3,1}};
            const auto shade = lights.shade(1,pose,eye);
            CHECK(shade.face(centre,front,0xf3c685) == shade(a,b,c,0xf3c685));
        }
    }
}

void validation() {
    Lighting3D scene;
    CHECK(!scene.add({},Light3D{.kind=9}));
    CHECK(!scene.add({},Light3D{.kind=Light3D::Point,.range=0}));
    CHECK(!scene.add({},Light3D{.kind=Light3D::Spot,.innerAngle=50,.outerAngle=45}));
    CHECK(!scene.add({},ReflectionProbe3D{.range=-1}));
    CHECK(!scene.occluder(5,{}, {1,1,-1}));
    CHECK(!Surface3D{.metallic=2}.valid());
    CHECK(!Surface3D{.bakePY=0x1000000}.valid());
    CHECK(!scene.add({},Light3D{.kind=Light3D::Point,.range=1e30f}));
#if ALPHA_PS1
    static_assert(sizeof(Lighting3D) <= 1024);
    for (unsigned i=0; i<4; ++i) CHECK(scene.add({},Light3D{}));
    CHECK(!scene.add({},Light3D{}));
    for (unsigned i=0; i<16; ++i) CHECK(scene.occluder(i+1,{}));
    CHECK(!scene.occluder(17,{}));
    scene.clear();
    CHECK(scene.add({},Light3D{}) && scene.occluder(1,{}));
#endif
}
}

int main() {
    sources();
    shadows();
#if !ALPHA_PS1
    indexedShadows();
#endif
    baking();
    response();
    primitiveSamples();
    validation();
}
