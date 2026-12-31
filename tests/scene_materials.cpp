#include "Check.hpp"
#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/Material.hpp>
#include <Alpha/Engine/Drawable.hpp>
#include <Alpha/Engine/MeshRenderer.hpp>
#include <Alpha/Engine/MeshTint.hpp>
#include <Alpha/Engine/detail/SceneMaterials.hpp>
#include <Alpha/Engine/Levels/Geometry.hpp>
#include <Alpha/Engine/WorldAssets.hpp>
#include <thread>

using namespace Alpha::Engine;

namespace {
namespace ship = GameMaterials::shipMaterial;
void checkPairedTransfers(Runtime& runtime) {
    constexpr unsigned bytes = 3 * (sizeof(ModelVertex) + sizeof(std::uint32_t));
    constexpr WorldAsset files[]{{ship::path, WorldAssetKind::Texture, 32},
                                 {"models/triangle.obj", WorldAssetKind::Model, bytes}};
    constexpr unsigned keys[]{0, 1}, offsets[]{0, 2};
    WorldAssetPlan plan{files, keys, offsets, 4096, 32 + bytes};
    WorldAssets<1, detail::StreamModels<Runtime>, detail::StreamModels<Runtime, true>> assets;
    MUST(assets.open(runtime, plan, 1));
    const auto index = assets.usage().ram;
    CHECK(index == 2 * sizeof(detail::RegionRecord));
    auto* stage = assets.stage();
    auto advance = [&] { return MUST(stage->prepare(stage->context, 0, false)); };
    CHECK(!advance() && assets.usage().operations == 2 && assets.usage().staging > bytes);
    for (unsigned i = 0; i < 10000 && !advance(); ++i) std::this_thread::yield();
    CHECK(assets.usage().loads == 2 && !assets.usage().staging);
    CHECK(assets.usage().ram == index + 32 + bytes && assets.usage().peakRam <= plan.ramBudget);
    auto resources = runtime.resources();
    CHECK(MUST(ship::get(resources))->texture().width == 4);
    auto model = MUST(resources.load<Model>(files[1].path));
    stage->rollback(stage->context, 0);
    CHECK(assets.usage().ram == index && !assets.usage().vram && assets.usage().releases == 2);
    CHECK(model->vertices[2].u == .5f);
}
constexpr Drawable quad{.space = "screen", .shape = "quad", .width = 20, .height = 12};
const Material material{.source = "materials/ship.material.json", .r = .5f};

struct Spark {
    static constexpr auto shader = "shaders/spark.slang";
    static constexpr auto texture = "materials/ship.amaterial";
    float speed = 1.25f;
};

struct Glow {
    static constexpr auto shader = "shaders/glow.slang";
};

struct Wind { static constexpr auto type = "Wind"; float speed = 1; };
struct Tint { static constexpr auto type = "Tint"; float amount = 1; };
struct Mist { static constexpr auto type = "Mist"; float density = 1; };

void checkSelection(auto&& resources) {
    detail::SceneObjects scene;
    GameFrame frame;
    auto* object = MUST(scene.createObject("sail"));
    MUST(object->addComponent(quad));
    auto render = [&] {
        frame.begin();
        return detail::renderScene(scene, frame, resources);
    };
    MUST(object->addComponent<Wind>());
    MUST(render());
    CHECK(frame.frame().count == 1 && frame.frame().commands[0].color == 0x80ffff);
    MUST(object->addComponent<Tint>());
    MUST(render());
    CHECK(frame.frame().count == 1 && frame.frame().commands[0].color == 0xff80ff);
    MUST(object->addComponent<Mist>());
    CHECK_ERROR(render());
    CHECK(!frame.frame().count);
    MUST(object->addComponent(Material{.source = "materials/wind_mist.mat"}));
    MUST(render());
    CHECK(frame.frame().count == 1 && frame.frame().commands[0].color == 0xffff80);
}

void checkGeometry(auto&& resources) {
    const AssetRef<Model> ref{"models/triangle.obj"};
    auto model = MUST(ref.load(resources));
    CHECK(model->vertices.size() == 3 && model->indices.size() == 3);
    CHECK(model->vertices[2].u == .5f && model->vertices[2].nz == 1);
    CHECK(MUST(resources.template loadAsync<Model>(ref.path).get()).get() == model.get());
    MUST(resources.unload(ref.path));
    CHECK(model->vertices[0].x == -1 && MUST(ref.load(resources)).version() != model.version());
    CHECK_ERROR(resources.template load<Model>("models/missing.obj"));

    detail::SceneObjects scene;
    GameFrame frame;
    GameMeshRenderer meshes;
    auto* object = MUST(scene.createObject("triangle"));
    auto render = [&] {
        frame.begin();
        return detail::renderScene(scene, frame, resources, &meshes, 320, 240);
    };
    MUST(object->addComponent(MeshRenderer{ref}));
    MUST(render());
    CHECK(frame.frame().count == 1 && frame.frame().commands[0].color == 0xffffff);
    MUST(object->addComponent(MeshTint{0x88bbee}));
    MUST(render());
    CHECK(frame.frame().count == 1 && frame.frame().commands[0].color == 0x88bbee);
    MUST(object->removeComponent<MeshTint>());
    auto* sun = MUST(scene.createObject("sun"));
    MUST(sun->addComponent(Light3D{.color=0xff0000}));
    MUST(render());
    CHECK(frame.frame().count == 1);
    const auto color = frame.frame().commands[0].color;
    CHECK((color >> 16) > (color & 255));
    auto* surface = MUST(object->addComponent(Surface3D{.roughness=2}));
    CHECK_ERROR(render());
    CHECK(frame.frame().count == 0);
    surface->roughness = .5f;
    sun->setActive(false);
    MUST(render());
    CHECK(frame.frame().count == 1 && frame.frame().commands[0].color == 0xffffff);
    MUST(object->addComponent(material));
    MUST(render());
    CHECK(frame.frame().count == 1);
    auto cmd = frame.frame().commands[0];
    CHECK(cmd.mapping.mapped && cmd.mapping.corners[2].u == 2 && cmd.mapping.corners[2].v == 2);
    MUST(object->removeComponent<MeshRenderer>());
    auto* drawable = MUST(object->addComponent(Drawable{.model = ref}));
    MUST(render());
    CHECK(frame.frame().count == 1 && frame.frame().commands[0].points[0].x == cmd.points[0].x);
    *drawable = Drawable{.shape = "quad"};
    MUST(render());
    CHECK(frame.frame().count == 2);
    drawable->clear();
    auto* fields = MUST(object->addComponent<VertexAttributes>());
    for (auto v : model->vertices) {
        MUST(drawable->addVertex(v.x, v.y, v.z, v.u, v.v));
        MUST(fields->append("flow", v.u, v.v));
    }
    MUST(drawable->addTriangle(0, 1, 2));
    MUST(render());
    CHECK(frame.frame().count == 1 && frame.frame().commands[0].points[0].x == cmd.points[0].x);
    MUST(fields->append("flow", 0, 0));
    CHECK_ERROR(render());
    CHECK(!frame.frame().count);
}

void checkDeferredTints() {
    constexpr Vec3 vertices[]{{-.5f,-.5f,.5f},{.5f,-.5f,.5f},{.5f,.5f,.5f},{-.5f,.5f,.5f},
                              {-.5f,-.5f,-.5f},{.5f,-.5f,-.5f},{.5f,.5f,-.5f},{-.5f,.5f,-.5f}};
    constexpr unsigned indices[]{0,1,2,0,2,3,1,5,6,1,6,2,5,4,7,5,7,6,
                                 4,0,3,4,3,7,3,2,6,3,6,7,4,5,1,4,1,0};
    GameMeshRenderer meshes;
    GameFrame reference, batched;
    auto check = [&](Transform pose, bool cull) {
        reference.begin();
        batched.begin();
        auto reset = [&] {
            MUST(meshes.begin(320,240));
            meshes.setSurface({}, {}, 0x80ff80);
        };
        reset();
        unsigned expectedMask = 0, sampledMask = 0;
        auto tint = [](unsigned index) { return 0xcc00eeu + (index << 8); };
        for (unsigned i=0; i<12; ++i) {
            const auto before = meshes.size();
            MUST(meshes.draw(pose, vertices, 8, indices + i*3, 3, tint(i), cull));
            if (meshes.size() > before) expectedMask |= 1u << i;
        }
        MUST(meshes.submit(reference));
        reset();
        auto sample = [&](unsigned i) {
            CHECK(i < 12 && !(sampledMask & (1u << i)));
            sampledMask |= 1u << i;
            return tint(i);
        };
        MUST(meshes.draw(pose, vertices, 8, indices, 36, 0xffffff, cull, false, MeshTriangleTints{sample}));
        CHECK(sampledMask == expectedMask);
        MUST(meshes.submit(batched));
        const auto a = reference.frame(), b = batched.frame();
        CHECK(a.count == b.count);
        for (unsigned i=0; i<a.count; ++i) {
            CHECK(a.commands[i].color == b.commands[i].color);
            for (unsigned j=0; j<3; ++j) {
                CHECK(a.commands[i].points[j].x == b.commands[i].points[j].x);
                CHECK(a.commands[i].points[j].y == b.commands[i].points[j].y);
            }
        }
        return sampledMask;
    };
    CHECK(check({}, true) == 3);
    CHECK(check({}, false) == 0xfff);
    CHECK(check({.scale={-1,1,1}}, true) == 0xffc);
    CHECK(check({.position={.5f,0,0}}, true) == 3);
    CHECK(check({.position={1,0,3},.rotation={11,32,-16},.scale={2,2,1}}, true));
    CHECK(!check({.position={0,0,10}}, false));
}

void checkLitFace() {
    if constexpr (!GameLimits::dynamic) return;
    Lighting3D lights;
    GameFrame frame;
    GameMeshRenderer meshes;
    const Transform pose{.scale={4,4,1}}, eye{.position={0,0,6}};
    CHECK(lights.add({},Light3D{}));
    CHECK(lights.occluder(2,Transform{.position={0,0,2}}));
    const auto shade = lights.shade(1,pose,eye.position);
    frame.begin();
    MUST(meshes.begin(320,240,eye,{}));
    MUST(Levels::solid(meshes,pose,Levels::Role::Cube,0x808080,false,false,&shade));
    MUST(meshes.submit(frame));
    auto view = frame.frame();
    CHECK(view.count > 12);
    bool shadow = false, bright = false;
    for (unsigned i=0; i<view.count; ++i) {
        const auto& tri = view.commands[i];
        const auto& vertex = tri.points[0];
        const auto x = std::abs(int(vertex.x)-160), y = std::abs(int(vertex.y)-120);
        if (x < 25 && y < 25 && tri.color < 0x202020) shadow = true;
        if ((x > 40 || y > 40) && tri.color > 0x606060) bright = true;
    }
    CHECK(shadow && bright);
    frame.begin();
    MUST(meshes.begin(320,240,eye,{}));
    MUST(Levels::solid(meshes,pose,Levels::Role::Cube,7,true,false,&shade));
    MUST(meshes.submit(frame));
    CHECK(frame.frame().count == 2 && frame.frame().commands[0].color == 7);
}

void checkNativeGeometry(auto&& resources) {
    detail::SceneObjects scene;
    GameFrame frame;
    GameMeshRenderer meshes;
    auto render = [&](bool native) {
        frame.begin();
        auto* renderer = detail::SceneGeometry::present(scene, native) ? &meshes : nullptr;
        MUST(detail::renderScene(scene, frame, resources, renderer, 320, 240, native));
        return frame.frame();
    };
    auto* model = MUST(scene.createObject("model"));
    CHECK(!detail::hasSceneDraws(scene) && render(true).objectCount == 0);
    MUST(model->addComponent<Camera3D>());
    CHECK(detail::hasSceneDraws(scene) && render(true).objectCount == 1);
    MUST(model->removeComponent<Camera3D>());
    MUST(model->addComponent<GraphicsProfile>());
    CHECK(detail::hasSceneDraws(scene) && render(true).objectCount == 1);
    MUST(model->removeComponent<GraphicsProfile>());
    auto* light = MUST(model->addComponent<Light3D>());
    CHECK(detail::hasSceneDraws(scene) && render(true).objectCount == 1);
    auto reader = frame.frame().objects[0].components;
    CHECK(reader.find && reader.find(reader.context,Light3D::type).instance == light);
    MUST(model->removeComponent<Light3D>());
    auto* probe = MUST(model->addComponent<ReflectionProbe3D>());
    CHECK(detail::hasSceneDraws(scene) && render(true).objectCount == 1);
    reader = frame.frame().objects[0].components;
    CHECK(reader.find && reader.find(reader.context,ReflectionProbe3D::type).instance == probe);
    MUST(model->removeComponent<ReflectionProbe3D>());
    MUST(model->addComponent(GameMesh<3, 3>{{{-1,-1,0}, {1,-1,0}, {0,1,0}}, {0,1,2}}));
    CHECK(!detail::hasSceneDraws(scene) && render(true).count == 1);
    MUST(model->removeComponent<GameMesh<3, 3>>());
    MUST(model->addComponent(MeshRenderer{{"models/triangle.obj"}}));
    auto* shape = MUST(scene.createObject("shape"));
    MUST(shape->addComponent(Drawable{.shape = "quad"}));
    CHECK(scene.hasMeshes() && !detail::SceneGeometry::present(scene, true));
    RenderFrame native = render(true);
    CHECK(native.objectCount == 2 && native.count == 0);
    CHECK(!native.objects[0].get<MeshTint>());
    MUST(model->addComponent(MeshTint{0x88bbee}));
    native = render(true);
    CHECK(native.objects[0].get<MeshRenderer>() && native.objects[0].get<MeshTint>() &&
          native.objects[0].get<MeshTint>()->rgb == 0x88bbee && !native.objects[1].get<MeshTint>());
    MUST(model->addComponent(GameMesh<3, 3>{{{-1,-1,0}, {1,-1,0}, {0,1,0}}, {0,1,2}}));
    CHECK(detail::SceneGeometry::present(scene, true));
    auto mixed = render(true);
    CHECK(mixed.objectCount == 2 && mixed.count == 1);
    auto software = render(false);
    CHECK(software.objectCount == 0 && software.count == 4);
    MUST(model->removeComponent<GameMesh<3, 3>>());
    CHECK(!detail::SceneGeometry::present(scene, true));
    model->setActive(false);
    auto remaining = render(true);
    CHECK(remaining.objectCount == 1 && remaining.objects[0].id == shape->id() && remaining.count == 0);
}

void checkClasses(auto&& resources) {
    detail::SceneObjects scene;
    GameFrame frame;
    auto* object = MUST(scene.createObject("spark"));
    MUST(object->addComponent(quad));
    auto* spark = MUST(object->addComponent<Spark>());
    auto render = [&] { return detail::renderScene(scene, frame, resources); };
    MUST(render());
    const auto& cmd = frame.frame().commands[0];
    CHECK(cmd.w == 4 && cmd.h == 2 && cmd.surface.material && cmd.surface.material->shader == Spark::shader);
#if ALPHA_HAS_STATIC_REFLECTION
    const auto reader = cmd.surface.components;
    auto fields = reader.find(reader.context, "Spark");
    CHECK(fields.instance == spark && fields.count == 2 && fields.fields[1].kind == FieldKind::Float);
    CHECK(reader.find(reader.context, cmd.surface.material->components[0].c_str()).schema == fields.schema);
    FieldValue value;
    spark->speed = 3.5f;
    CHECK(fields.fields[1].read(fields.instance, value) && value.numbers[0] == 3.5f);
#endif
    frame.begin();
    MUST(object->addComponent<Glow>());
    CHECK_ERROR(render());
    CHECK(!frame.frame().count && !frame.frame().atlas.valid());
    auto* surface = MUST(object->addComponent(Material{.source = "materials/paint.mat"}));
    MUST(surface->setFloat("speed", 4.f));
    MUST(render());
    const auto& paint = frame.frame().commands[0];
    CHECK(paint.color == 0x802000 && paint.u == 2 && paint.w == 2 && paint.h == 2);
    const auto* style = paint.surface.material;
    CHECK(style && style->blend == "additive" && style->filter == "nearest" && style->state);
    CHECK(style->state->depth == Compare::LessEqual && style->components.size() == 2 && style->variants.size() == 1);
    CHECK(style->parameters.size() == 3 && style->parameters[0].numbers[0] == 4.f);
    CHECK(style->r == 1.f && style->offsetU == 0 && style->texture.empty() && style->source.empty());
    frame.begin();
    *surface = Material{.source = "materials/plain.mat", .g = .5f};
    MUST(render());
    CHECK(!frame.frame().commands[0].textured() && frame.frame().commands[0].color == 0xff8040);

    MUST(object->removeComponent<Drawable>());
    MUST(object->addComponent(GameMesh<3, 3>{{{-1,-1,0}, {1,-1,0}, {0,1,0}}, {0,1,2}}));
    frame.begin();
    *surface = Material{.source = "materials/paint.mat"};
    GameMeshRenderer meshes;
    MUST(detail::renderScene(scene, frame, resources, &meshes, 320, 240));
    CHECK(frame.frame().count == 1 && frame.frame().commands[0].color == 0x802000);
    CHECK(frame.frame().commands[0].surface.material && frame.frame().commands[0].w == 2);
}

void checkAssets(auto&& resources) {
    const char* path = "materials/paint.mat";
    const AssetRef<Texture> ref{"materials/ship.material.json"};
    auto image = MUST(ref.load(resources));
    auto texture = MUST(resources.template loadAsync<Texture>(ship::path).get());
    CHECK(image.get() == texture.get() && image->width == 4 && image->height == 2);
    CHECK(image->pixels.size() == 32 && image->pixels[0] == 255 && !image->pixels[7]);
    auto descriptor = MUST(resources.template load<Material>(ship::path));
    CHECK(descriptor->texture == ship::path);
    MUST(resources.unload(ref.path));
    CHECK(image->pixels[0] == 255 && MUST(ref.load(resources)).version() != image.version());
    auto paint = MUST(resources.template load<Material>(path));
    auto copy = MUST(resources.template loadAsync<Material>(path).get());
    CHECK(copy.get() == paint.get() && paint.version() && copy.version() == paint.version());
    CHECK(paint->valid() && paint->texture == "materials/ship.amaterial" && paint->parameters.size() == 3);
    MUST(resources.unload(path));
    CHECK(paint->parameters[0].numbers[0] == 2.5f);
    CHECK(MUST(resources.template load<Material>(path)).version() != paint.version());
    CHECK_ERROR(resources.template load<Material>("materials/unknown.mat"));
    unsigned char bytes[4096];
    auto size = MUST(GameArchive::save(bytes, sizeof(bytes), *paint));
    Material roundTrip;
    MUST(GameArchive::load(bytes, size, roundTrip));
    CHECK(roundTrip.valid() && roundTrip.parameters == paint->parameters && roundTrip.variants == paint->variants);
    CHECK(roundTrip.state == paint->state && roundTrip.components == paint->components);
}

void checkFrame(auto&& resources) {
    GameFrame quads;
    DrawCommand triangle{};
    triangle.mapping = {{{1, 1}, {2, 1}, {1, 2}}, true};
    CHECK(quads.submit(triangle));
    quads.begin();
    CHECK(quads.submitScreenQuad({12, 14}, {4, 6}, 0x123456, Sprite{1, 2, 8, 8}, {1}));
    const auto& flipped = quads.frame().commands[0];
    CHECK(quads.frame().count == 1 && flipped.color == 0x123456 && !flipped.mapping.mapped);
    CHECK(flipped.points[0].x == 12 && flipped.points[0].y == 14);
    CHECK(flipped.points[1].x == 4 && flipped.points[1].y == 14);
    CHECK(flipped.points[2].x == 4 && flipped.points[2].y == 6);
    CHECK(flipped.points[3].x == 12 && flipped.points[3].y == 6);
    CHECK(flipped.u == 1 && flipped.v == 2 && flipped.w == 8 && flipped.h == 8 && flipped.surface.page == 1);
    quads.begin();
    CHECK(quads.fill(0, 0, 2, 3, 0xabcdef));
    CHECK(!quads.frame().commands[0].textured() && !quads.frame().commands[0].surface.page);

    detail::SceneObjects scene;
    GameFrame frame;
    auto* first = MUST(scene.createObject("ship"));
    first->transform().position = {100, 50, 0};
    auto* draw = MUST(first->addComponent(quad));
    auto* paint = MUST(first->addComponent(material));
    auto* second = MUST(scene.createObject("star"));
    MUST(second->addComponent(Sprite{1, 0, 2, 2}));
    auto* alias = MUST(second->addComponent(Material{.source = ship::path}));
    auto render = [&] { return detail::renderScene(scene, frame, resources); };
    MUST(render());
    const auto output = frame.frame();
    CHECK(output.count == 2 && output.atlas.valid());
    CHECK(output.atlas.width == 4 && output.atlas.height == 2);
    CHECK(output.atlas.rgba[0] == 255 && output.atlas.rgba[7] == 0);
    const auto& command = output.commands[0];
    CHECK(command.color == 0x808000 && command.w == 4 && command.h == 2);
    CHECK(command.points[0].x == 90 && command.points[0].y == 44);
    CHECK(command.points[2].x == 110 && command.points[2].y == 56);
    CHECK(output.commands[1].u == 1 && output.commands[1].w == 2 && output.commands[1].color == 0xff8000);
    CHECK(MUST(ship::get(resources))->texture().rgba == output.atlas.rgba);

    frame.begin();
    CHECK(frame.fill(0, 0, 2, 2, 0));
    alias->source = "materials/star.material.json";
    CHECK_ERROR(render());
    CHECK(frame.frame().count == 1 && !frame.frame().atlas.valid() && !frame.frame().pageCount);
    *second->getComponent<Sprite>() = Sprite{0, 0, 1, 1};
    MUST(render());
    CHECK(frame.frame().pageCount == 1 && frame.frame().count == 3);
    CHECK(frame.frame().commands[1].surface.page == 0 && frame.frame().commands[2].surface.page == 1);
    CHECK(frame.frame().texture(1)->width == 1 && !frame.frame().texture(2));
    frame.begin();
    CHECK(frame.fill(0, 0, 2, 2, 0));
    second->setActive(false);
    paint->offsetU = .5f;
    CHECK_ERROR(render());
    paint->scaleU = .5f;
    MUST(render());
    CHECK(frame.frame().count == 2 && frame.frame().commands[1].u == 2 && frame.frame().commands[1].w == 2);
    frame.begin(MUST(GameMaterials::starMaterial::get(resources))->texture());
    MUST(render());
    CHECK(frame.frame().atlas.width == 1 && frame.frame().pageCount == 1);
    CHECK(frame.frame().commands[0].surface.page == 1 && frame.frame().texture(1)->width == 4);
    frame.begin();
    draw->shape = "cube";
    CHECK_ERROR(render());
    *draw = quad;
    *paint = Material{.g = .5f};
    MUST(render());
    CHECK(frame.frame().count == 1 && !frame.frame().commands[0].textured());
    CHECK(frame.frame().commands[0].color == 0xff80ff);
}
}

int main(int, char** argv) {
    CHECK(!GameMaterials::index(nullptr));
    CHECK(!GameMaterials::index("materials/missing.mat"));
    CHECK(GameMaterials::index(ship::source) != 0);
    CHECK(GameMaterials::index(ship::source) == GameMaterials::index(ship::path));
    CHECK(GameMaterials::index(ship::source) != GameMaterials::index(GameMaterials::starMaterial::source));
    CHECK(!GameMaterials::texturePath(0) && !GameMaterials::texturePath(GameMaterials::count + 1));
    CHECK(!GameMaterials::texturePath(GameMaterials::index("materials/plain.mat")));
    CHECK(GameMaterials::texturePath(GameMaterials::index(ship::source)) == ship::path);
    CHECK(GameMaterials::texturePath(GameMaterials::index("materials/paint.mat")) == ship::path);
    auto config = MUST(Game::configuration(argv[0]));
    config.headless = true;
    config.silent = true;
    config.workers = 2;
    auto game = MUST(Game::create(argv[0], config));
    checkPairedTransfers(game);
    checkFrame(game.resources());
    checkAssets(game.resources());
    checkClasses(game.resources());
    checkSelection(game.resources());
    checkGeometry(game.resources());
    checkNativeGeometry(game.resources());
    checkDeferredTints();
    checkLitFace();
    auto* object = MUST(game.createObject("ship"));
    MUST(object->addComponent(quad));
    auto* paint = MUST(object->addComponent(material));
    MUST(game.tick(.01f));
    MUST(game.resources().unload(ship::path));
    MUST(game.tick(.01f));
    MUST(game.resources().unload(ship::path));
    paint->source = "materials/missing.material.json";
    CHECK_ERROR(game.tick(.01f));
    *paint = material;
    unsigned char bytes[512];
    const auto size = MUST(GameArchive::save(bytes, sizeof(bytes), *paint));
    paint->source.clear();
    MUST(GameArchive::load(bytes, size, *paint));
    CHECK(paint->source == "materials/ship.material.json" && paint->r == .5f);
    MUST(game.tick(.01f));
    MUST(game.shutdown());
}
