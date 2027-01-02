#include "Check.hpp"
#include "benchmarks/CityScene.hpp"
#include "MeshBatch.hpp"
#include "../src/modules/renderer/Materials.hpp"
#include "../src/modules/renderer/Meshes.hpp"
#include "../src/modules/renderer/SplitPlan.hpp"
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/MeshTint.hpp>
#include <Alpha/Engine/StaticMeshLod.hpp>
#include <cmath>
#include <limits>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

namespace {
void gpuVisibilityPlans() {
    constexpr auto threshold = MeshVisibility::minimumInstances;
    city::District city;
    auto frame = city.submit(true, true, threshold);
    CHECK(city.frame.visibility.size() == 1);
    const auto& plan = city.frame.visibility.front();
    CHECK(plan.grid && plan.grid == city.frame.visibilityGrid.get());
    CHECK(plan.lodDistance == 10 && plan.half.x > 0);
    for (unsigned i = 0; i < plan.levels.size(); ++i) {
        CHECK(plan.levels[i]);
        CHECK((*plan.levels[i])->indices.size() == city.geometry[i+2].indices.size());
    }
    unsigned deferred{};
    for (const auto& item : frame) {
        if (item.id <= 2) CHECK(!item.gpuVisibility);
        else {
            CHECK(item.gpuVisibility == &plan && plan.grid->matches(item.pass, item.visibility));
            ++deferred;
        }
    }
    CHECK(deferred == threshold);
    const auto before = plan.grid->depth;
    city.submit(true, true, threshold, 2.f);
    CHECK(city.frame.visibility.size() == 1 && city.frame.visibility.front().grid);
    CHECK(before != city.frame.visibility.front().grid->depth);
    city.submit(false, true, threshold);
    CHECK(city.frame.visibility.size() == 1 && !city.frame.visibility.front().grid);
    // Small batches and non-compute devices stay on the CPU.
    city.submit(true, true, threshold - 1);
    CHECK(city.frame.visibility.empty());
    const auto fallback = city.submit(true, false, threshold);
    CHECK(city.frame.visibility.empty() && fallback.size() < threshold);
    for (const auto& item : fallback) CHECK(!item.gpuVisibility);

    constexpr auto count = MeshVisibility::automaticInstances;
    for (bool mixed : {false, true}) {
        city.frame.discard();
        auto& items = city.frame.shards[0].quads;
        city.meshes.camera(0, 1, Camera3D{90}, {});
        const MeshRenderer source{{city.names[1]}};
        for (unsigned i = 0; i < count; ++i) {
            const auto length = mixed && i%2 == 0 ? 100.f : 1.f;
            city.meshes.add(0, i, source, {.position={0,0,-200.f-i*.01f}, .scale={1,1,length}});
            items.push_back(Quad{.id=i+1, .blend=MaterialBlend::Opaque});
        }
        const RenderQuality quality{.autoLod=true, .batchInstances=true, .lodDistance=10};
        MUST(city.meshes.begin(city.host, city.frame, {}, quality, GpuVisibility::Auto));
        MUST(city.meshes.finish(city.host, city.frame, quality, true));
        CHECK(city.frame.visibility.size() == (mixed ? 1u : 0u));
        for (const auto& item : items) CHECK(bool(item.gpuVisibility) == mixed);
    }
}

Drawable triangle() {
    Drawable mesh{.space = "screen"};
    const auto a = MUST(mesh.addVertex(-1, 0, 0, 0, 0));
    const auto b = MUST(mesh.addVertex(1, 0, 0, 1, 0));
    const auto c = MUST(mesh.addVertex(0, 1, 0, .5f, 1));
    CHECK(a == 0 && b == 1 && c == 2);
    MUST(mesh.addTriangle(a, b, c));
    MUST(mesh.setNormal(a, 0, 2, 0));
    MUST(mesh.setVertex(a, -.5f, 0, 0, 0, 0));
    CHECK(mesh.vertices[0].ny == 1 && mesh.vertices[1].nz == 1);
    return mesh;
}

void saveScene(std::string_view format) {
    Config config{.workers = 2, .headless = true};
    auto writer = MUST(Runtime::create(config));
    auto* camera = MUST(writer.createObject("Camera"));
    auto* model = MUST(writer.createObject("Model"));
    MUST(camera->addComponent(Camera3D{75, 3}));
    camera->transform().position = {0, 1, 3};
    MUST(model->addComponent(MeshRenderer{{"castle.fbx"}}));
    MUST(model->addComponent(Material{.source="stone.mat"}));
    auto* tinted = MUST(writer.createObject("Tinted"));
    MUST(tinted->addComponent(MeshRenderer{{"mesh.obj"}}));
    MUST(tinted->addComponent(MeshTint{0x88bbee}));
    auto* polygon = MUST(writer.createObject("Triangle"));
    MUST(polygon->addComponent(triangle()));
    const auto bytes = MUST(writer.serializeGame(format));
    auto runtime = MUST(Runtime::create(config));
    MUST(runtime.deserializeGame(bytes, format));
    auto* eye = runtime.findObject(camera->id());
    auto* castle = runtime.findObject(model->id());
    CHECK(eye && castle && eye->transform().position.z == 3);
    CHECK(eye->getComponent<Camera3D>()->verticalFov == 75 && eye->getComponent<Camera3D>()->priority == 3);
    CHECK(castle->getComponent<MeshRenderer>()->model.path == "castle.fbx");
    CHECK(castle->getComponent<Material>()->source == "stone.mat");
    CHECK(!castle->getComponent<MeshTint>());
    auto* colored = runtime.findObject(tinted->id());
    CHECK(colored && colored->getComponent<MeshTint>() && colored->getComponent<MeshTint>()->rgb == 0x88bbee);
    const auto* restored = runtime.findObject(polygon->id())->getComponent<Drawable>();
    CHECK(restored && restored->space == "screen" && restored->shape.empty());
    CHECK(restored->vertices.size() == 3 && restored->vertices[0].x == -.5f && restored->vertices[0].ny == 1);
    CHECK(restored->indices == std::vector<std::uint32_t>{0, 1, 2});
}

struct Provider {
    unsigned loads{}, logs{};
    bool missing{};
    Model model{};
    std::uint64_t version = 10;
};

void drawables(Host host) {
    Meshes geometry(2);
    Snapshot frame(2), previous(2);
    auto queue = [&](unsigned worker, std::uint64_t id, const Drawable& source, Transform t = {}) {
        auto& items = frame.shards[worker].quads;
        MUST(geometry.add(worker, items.size(), id, source, t));
        items.push_back(Quad{.id=id});
    };
    auto custom = triangle();
    queue(0, 1, custom);
    queue(0, 1, custom);
    MUST(custom.setVertex(0, -2, 0, 0, 0, 0));
    MUST(geometry.resolve(host, frame));
    auto first = frame.collect();
    CHECK(first.size() == 2 && first[0].mesh->model == first[1].mesh->model);
    const auto old = *first[0].mesh->model;
    CHECK(old.version() && old->vertices[0].x == -.5f);
    std::swap(frame, previous);
    queue(1, 1, custom);
    MUST(geometry.resolve(host, frame));
    const auto second = frame.collect()[0].mesh->model->version();
    CHECK(second != old.version() && (*frame.meshes[0].model)->vertices[0].x == -2);
    CHECK(first[0].mesh->model->version() == old.version());
    previous.discard();
    CHECK(old->vertices[0].x == -.5f);

    custom.space = "world";
    queue(0, 1, custom);
    MUST(geometry.resolve(host, frame));
    const auto world = frame.collect();
    CHECK(world.front().world() && world.front().mesh->model->version() == second);
    std::swap(custom.indices[1], custom.indices[2]);
    queue(1, 1, custom);
    MUST(geometry.resolve(host, frame));
    CHECK(frame.collect()[0].mesh->model->version() != second);

    Drawable icon{.space = "screen", .shape = "circle", .segments = 16, .width = 20, .height = 30};
    queue(0, 2, icon, Transform{.position={50, 80, 3}, .rotation={0, 0, 90}});
    icon.space = "world";
    queue(1, 3, icon);
    icon.segments = 18;
    queue(1, 4, icon, Transform{.position={0, 0, 1}});
    frame.shards[1].quads.push_back(Quad{.z=1, .id=5});
    frame.shards[1].quads.push_back(Quad{.z=7, .id=6});
    MUST(geometry.resolve(host, frame));
    auto sorted = frame.collect();
    CHECK(frame.models.size() == 2 && sorted[0].world() && sorted[1].world());
    CHECK(sorted[0].id == 3 && sorted[0].mesh->model == sorted[3].mesh->model);
    CHECK(sorted[1].mesh->model != sorted[0].mesh->model);
    CHECK(sorted[2].id == 5 && sorted[3].id == 2 && sorted[4].id == 6);
    CHECK(sorted[3].mesh->screen && sorted[3].z == 3);
    WindowView view{.camera={10, 20, 2}};
    std::vector<Quad> scratch;
    const auto projected = view.project(sorted, scratch);
    const auto rows = meshConstants(projected[3], 160, 240);
    CHECK(std::abs(rows.rowX[1] - .75f) < .0001f && std::abs(rows.rowY[0] - 1.f/3) < .0001f);
    CHECK(std::abs(rows.rowX[3]) < .0001f && std::abs(rows.rowY[3]) < .0001f);
    CHECK(rows.rowW == std::array{0.f, 0.f, 0.f, 1.f} && sorted[3].camera == Camera2D{});

    auto& provider = *static_cast<Provider*>(host.context);
    const auto loads = provider.loads;
    host.assetEpoch = [](void* ctx) noexcept { return static_cast<Provider*>(ctx)->version; };
    RenderFrame mixed{};
    mixed.meshViewport = RenderFrame::MeshViewport::fit(80, 60, 320, 240, 800, 600);
    host.frame = &mixed;
    queue(0, 7, Drawable{.space="screen", .model={"mesh.obj"}});
    geometry.add(1, 0, MeshRenderer{{"mesh.obj"}}, {});
    frame.shards[1].quads.push_back(Quad{.id=8});
    MUST(geometry.resolve(host, frame));
    CHECK(provider.loads == loads + 1 && frame.models.size() == 1);
    CHECK(frame.meshes[0].model == frame.meshes[1].model && frame.meshes[0].screen != frame.meshes[1].screen);
    for (auto& mesh : frame.meshes) {
        if (mesh.screen) {
            CHECK(mesh.rowX[3] == 0 && mesh.rowY[3] == 0);
            continue;
        }
        const auto output = meshConstants(Quad{.mesh = &mesh}, 800, 600);
        CHECK(std::abs(output.rowX[3] / output.rowW[3] + .4f) < .0001f);
        CHECK(std::abs(output.rowY[3] / output.rowW[3] + .4f) < .0001f);
        CHECK(std::abs(output.rowY[1] + .4f * std::sqrt(3.f)) < .0001f);
    }
    host.frame = nullptr;
    frame.discard();
    queue(0, 7, Drawable{.model={"mesh.obj"}});
    MUST(geometry.resolve(host, frame));
    CHECK(provider.loads == loads + 1 && frame.models.size() == 1);
    frame.discard();
    ++provider.version;
    queue(0, 7, Drawable{.model={"mesh.obj"}});
    MUST(geometry.resolve(host, frame));
    CHECK(provider.loads == loads + 2 && frame.models[0].version() == provider.version);
    frame.discard();
    MUST(geometry.resolve(host, frame));
    CHECK(frame.meshes.empty() && frame.models.empty());
}

void meshLighting(Host host) {
    Meshes geometry(2);
    Snapshot frame(2), retained(2);
    Transform lampPose{.position={0,0,4}};
    Light3D lamp{.kind=Light3D::Point,.color=0xff0000,.intensity=6,.range=8};
    RenderObject source{.id=1,.transform=&lampPose,
        .components={&lamp,[](const void* context,const char* type) noexcept -> ComponentView {
            if (std::string_view(type)==Light3D::type) return {context};
            return {};
        },1}};
    auto cube=[&](std::uint64_t id, float z) {
        auto& quads=frame.shards[0].quads;
        geometry.primitive(0,quads.size(),"cube",{.position={0,0,z}});
        quads.push_back(Quad{.id=id,.color={1,1,1,.75f}});
    };
    geometry.lighting(1,source,false);
    cube(2,0);
    cube(3,2);
    MUST(geometry.resolve(host,frame));
    const auto& items=frame.shards[0].quads;
    CHECK(items[0].mesh->irradiance && items[1].mesh->irradiance);
    const auto& shaded=*items[0].mesh->irradiance;
    const auto& front=*items[1].mesh->irradiance;
    CHECK(front[4]>shaded[4] && front[4]>front[5] && front[6]==1);
    CHECK(items[1].color[3]==.75f);
    // A later unlit or failed frame must not alter captured GPU inputs.
    std::swap(frame,retained);
    lamp.intensity=-1;
    geometry.lighting(0,source,false);
    cube(3,2);
    CHECK_ERROR(geometry.resolve(host,frame));
    frame.discard();
    cube(3,2);
    MUST(geometry.resolve(host,frame));
    CHECK(!frame.shards[0].quads[0].mesh->irradiance && frame.irradiance.empty());
    CHECK(front[4]>shaded[4]);
}

void groupInstances() {
    Snapshot frame(2);
    Asset<Model> models[2];
    Asset<Texture> textures[2];
    MeshDraw meshes[]{{.model=&models[0]}, {.model=&models[1]}};
    auto add = [&](unsigned id, unsigned index, float depth) -> Quad& {
        return frame.shards[id % 2].quads.emplace_back(
            Quad{.z=depth, .id=id, .blend=MaterialBlend::Opaque, .mesh=&meshes[index]});
    };
    auto checkOrder = [&](std::initializer_list<unsigned> ids) {
        auto items = frame.collect();
        CHECK(items.size() == ids.size());
        unsigned i{};
        for (auto id : ids) CHECK(items[i++].id == id);
    };
    auto run = [&] {
        add(1, 0, 1);
        add(2, 1, 2);
        add(3, 0, 3);
    };
    run();
    checkOrder({1,2,3});
    frame.groupInstances = true;
    run();
    checkOrder({1,3,2});
    run();
    add(4, 1, 3);
    add(5, 0, 4);
    checkOrder({1,2,3,4,5});
    add(1, 0, 1);
    add(2, 1, 2).state.depthWrite = 0;
    add(3, 0, 3);
    add(4, 1, 4).pass = 1;
    add(5, 0, 5).pass = 1;
    checkOrder({1,2,3,4,5});
    add(1, 0, 1).texture = &textures[0];
    add(2, 0, 2).texture = &textures[1];
    add(3, 0, 3).texture = &textures[0];
    checkOrder({1,3,2});
    add(1, 0, 1);
    add(2, 0, 2).filter = MaterialFilter::Nearest;
    add(3, 0, 3);
    checkOrder({1,3,2});
    frame.discard();
    CHECK(!frame.groupInstances);
}

void sharedGeometry(Host host) {
    Meshes geometry(2);
    Snapshot frame(2), retained(2);
    RenderQuality quality{.batchInstances=true};
    auto add = [&](unsigned worker, unsigned id, const Drawable& source, MaterialBlend blend = MaterialBlend::Opaque) {
        auto& items = frame.shards[worker].quads;
        MUST(geometry.add(worker, items.size(), id, source, Transform{.position={float(id),0,0}}));
        items.push_back(Quad{.id=id, .blend=blend});
    };
    auto resolve = [&] {
        MUST(geometry.begin(host, frame, {}, quality));
        MUST(geometry.finish(host, frame, quality, true));
        return frame.collect();
    };
    auto mesh = triangle();
    mesh.space = "world";
    add(0, 1, mesh);
    add(1, 2, mesh);
    add(1, 3, mesh, MaterialBlend::Alpha);
    const auto first = resolve();
    CHECK(frame.models.size() == 1 && first.size() == 3);
    CHECK(compatibleMeshes(first[0], first[1], 1, 1));
    CHECK(!compatibleMeshes(first[0], first[2], 1, 1));
    CHECK(first[0].mesh->rowX != first[1].mesh->rowX);
    const auto version = frame.models[0].version();
    std::swap(frame, retained);

    auto different = mesh;
    MUST(different.setNormal(0, 1, 0, 0));
    auto reversed = mesh;
    std::swap(reversed.indices[1], reversed.indices[2]);
    add(0, 1, different);
    add(0, 3, reversed);
    add(1, 2, mesh);
    const auto split = resolve();
    CHECK(frame.models.size() == 3 && split[0].mesh->model->version() != version);
    CHECK(split[1].mesh->model->version() == version);
    CHECK((*split[0].mesh->model)->vertices[0].nx == 1 && (*first[0].mesh->model)->vertices[0].ny == 1);
    frame.discard();

    // A changed object on the first worker can reuse an existing alias.
    add(0, 1, mesh);
    add(1, 2, mesh);
    const auto joined = resolve();
    CHECK(frame.models.size() == 1 && joined[0].mesh->model->version() == version);
    frame.discard();
    quality.batchInstances = false;
    add(0, 1, mesh);
    add(1, 2, mesh);
    const auto separate = resolve();
    CHECK(frame.models.size() == 2 && separate[0].mesh->model != separate[1].mesh->model);
}

void cachedDrawables(Host host) {
    Meshes geometry(2);
    Snapshot frame(2);
    auto mesh = triangle();
    auto add = [&](unsigned worker, unsigned id, unsigned pass = 0) {
        auto& items = frame.shards[worker].quads;
        MUST(geometry.add(worker, items.size(), id, mesh, Transform{.position={float(id),0,0}}));
        items.push_back(Quad{.id=id, .pass=pass});
    };
    auto version = [&](unsigned worker, unsigned index) {
        const auto& quad = frame.shards[worker].quads[index];
        CHECK(quad.mesh && quad.mesh->rowX[3] == float(quad.id));
        return quad.mesh->model->version();
    };
    add(0, 1);
    add(1, 2);
    MUST(geometry.resolve(host, frame));
    const auto first = version(0, 0), second = version(1, 0);
    frame.discard();

    // An object may move between workers or participate in multiple passes.
    // Cached, unlit draws need neither a load job nor a projection barrier.
    auto local = host;
    local.jobs.dispatch = nullptr;
    add(0, 2);
    add(1, 1);
    add(1, 2, 1);
    MUST(geometry.resolve(local, frame));
    CHECK(frame.models.size() == 2 && version(0, 0) == second);
    CHECK(version(1, 0) == first && version(1, 1) == second);
    frame.discard();

    // Insertions, queue growth and eviction must not invalidate cache hits.
    add(0, 1);
    for (unsigned i = 3; i <= 160; ++i) add(0, i);
    MUST(geometry.resolve(host, frame));
    CHECK(frame.models.size() == 159 && version(0, 0) == first);
    CHECK(version(0, 158) != first);
    frame.discard();
    add(1, 1);
    add(0, 2);
    MUST(geometry.resolve(host, frame));
    CHECK(frame.models.size() == 2 && version(1, 0) == first && version(0, 0) != second);
}

void automaticLod(Host host) {
    const Drawable sphere{.shape="sphere", .segments=64};
    auto dense = MUST(primitive("sphere", sphere.segments));
    Provider provider{.model={dense.vertices, dense.indices}};
    host.context = &provider;
    host.jobs.context = &provider;
    const RenderQuality automatic{.autoLod=true, .lodDistance=8};
    Meshes geometry(2);
    Snapshot frame(2), retained(2);
    auto render = [&](const RenderQuality& quality, float z) {
        frame.discard();
        geometry.camera(0, 1, Camera3D{}, Transform{.position={0,0,3}});
        auto queue = [&](unsigned worker, unsigned id, float depth) {
            auto& items = frame.shards[worker].quads;
            MUST(geometry.add(worker, items.size(), id, sphere, Transform{.position={0,0,depth}}));
            items.push_back(Quad{.id=id});
        };
        queue(0, 2, 0);
        queue(0, 3, z);
        queue(1, 4, z);
        MUST(geometry.begin(host, frame, {}, quality));
        MUST(geometry.finish(host, frame, quality, true));
    };
    auto model = [](const Quad& q) -> const Asset<Model>& {
        CHECK(q.mesh && q.mesh->model && *q.mesh->model);
        return *q.mesh->model;
    };
    render(automatic, -48);
    const auto& full = model(frame.shards[0].quads[0]);
    const auto& reduced = model(frame.shards[0].quads[1]);
    CHECK(full->indices.size() == dense.indices.size());
    CHECK(!reduced->indices.empty() && reduced->indices.size() < full->indices.size());
    CHECK(reduced->indices.size() % 3 == 0);
    for (auto i : reduced->indices) CHECK(i < reduced->vertices.size());
    CHECK(model(frame.shards[1].quads[0])->vertices.data() == reduced->vertices.data());
    const auto version = reduced.version();
    const auto count = reduced->indices.size();
    std::swap(frame, retained);

    render(automatic, -48);
    const auto& reused = model(frame.shards[1].quads[0]);
    CHECK(reused.version() == version && reused->vertices.data() == reduced->vertices.data());
    render(automatic, -1);
    CHECK(model(frame.shards[1].quads[0])->indices.size() == dense.indices.size());
    render({}, -48);
    CHECK(model(frame.shards[0].quads[1])->indices.size() == dense.indices.size());

    // An explicit MeshLod owns the choice even when its authored model is dense.
    const MeshRenderer mesh{{"full.obj"}};
    const MeshLod manual{.distant={"authored.obj"}, .distantDistance=10};
    host.loadAsset = [](void* p, const char* path, const char* type, AssetView* out, char*, std::size_t) noexcept {
        auto& data = *static_cast<Provider*>(p);
        CHECK(std::string_view(path) == "authored.obj");
        *out = {type, sizeof(Model), alignof(Model), &data.model, data.version};
        return true;
    };
    frame.discard();
    geometry.add(0, 0, mesh, Transform{.position={0,0,-48}}, &manual);
    frame.shards[0].quads.push_back(Quad{.id=5});
    MUST(geometry.begin(host, frame, {}, automatic));
    MUST(geometry.finish(host, frame, automatic, true));
    CHECK(model(frame.shards[0].quads[0])->vertices.data() == dense.vertices.data());
    const auto& prior = model(retained.shards[0].quads[1]);
    CHECK(prior.version() == version && prior->indices.size() == count);
    CHECK(full->indices.size() == dense.indices.size());
}

void importedLod(Host host) {
    auto full = MUST(primitive("sphere",64));
    StaticMeshLod source(full.vertices,full.indices);
    auto bounds = source.bounds(full.vertices);
    auto medium = source.simplify<MeshData>(bounds,1);
    auto distant = source.simplify<MeshData>(bounds,2);
    auto skyline = source.simplify<MeshData>(bounds,3);
    CHECK(!skyline.indices.empty() && skyline.indices.size() < distant.indices.size());
    CHECK(distant.indices.size() < medium.indices.size() && !distant.indices.empty());
    struct Files {
        std::array<Model,4> models;
        std::array<std::string,4> keys;
        std::uint64_t epoch{1}, revision{1};
        unsigned loads{};
        bool missing{};
    } files;
    files.models[0] = {full.vertices,full.indices};
    files.models[1] = {medium.vertices,medium.indices};
    files.models[2] = {distant.vertices,distant.indices};
    files.models[3] = {skyline.vertices,skyline.indices};
    files.keys = {"models/globe.amesh",source.path(source.prefix(),1),source.path(source.prefix(),2),
                  source.path(source.prefix(),3)};
    host.context = &files;
    host.assetEpoch = [](void* p) noexcept { return static_cast<Files*>(p)->epoch; };
    host.loadAsset = [](void* p, const char* path, const char* type, AssetView* out, char*, std::size_t) noexcept {
        auto& f = *static_cast<Files*>(p);
        ++f.loads;
        for (unsigned i=0;i<f.keys.size();++i) {
            if (f.keys[i]!=path || (i>=2 && f.missing)) continue;
            *out = {type,sizeof(Model),alignof(Model),&f.models[i],10*f.revision+i};
            return true;
        }
        return false;
    };
    host.nextResourceVersion = nullptr; // An imported mesh must never need CPU simplification.
    Meshes geometry(1);
    Snapshot frame(1);
    const MeshRenderer mesh{{files.keys[0]}};
    const RenderQuality automatic{.autoLod=true,.lodDistance=10};
    auto render = [&](RenderQuality quality,float distance,float scale=1) {
        frame.discard();
        geometry.camera(0,1,Camera3D{},Transform{});
        geometry.add(0,0,mesh,Transform{.position={0,0,-distance},.scale={scale,scale,scale}});
        auto& item = frame.shards[0].quads.emplace_back(Quad{.id=2});
        MUST(geometry.begin(host,frame,{},quality));
        auto before = files.loads;
        MUST(geometry.finish(host,frame,quality,true));
        CHECK(files.loads == before);
        return item.mesh->model->get();
    };
    CHECK(render({},1) == &files.models[0] && files.loads == 1);
    CHECK(render(automatic,1) == &files.models[0] && files.loads == 4);
    CHECK(render(automatic,10) == &files.models[1] && files.loads == 4);
    CHECK(render(automatic,30) == &files.models[2] && files.loads == 4);
    CHECK(render(automatic,89) == &files.models[2]);
    CHECK(render(automatic,90) == &files.models[3] && files.loads == 4);
    CHECK(render(automatic,90,80) == &files.models[2]);
    files.missing = true;
    ++files.epoch;
    CHECK(render(automatic,50) == &files.models[1]);
    CHECK(render(automatic,150) == &files.models[1]);
    files.missing = false;
    ++files.epoch;
    CHECK(render(automatic,50) == &files.models[2]);
    ++files.revision;
    ++files.epoch;
    full.vertices.front().u += .25f;
    CHECK(render(automatic,50) == &files.models[0]); // No sidecars for this revision.
    const auto attempts = files.loads;
    CHECK(render(automatic,20) == &files.models[0] && files.loads == attempts);
    CHECK(source.path(source.prefix(),1) != files.keys[1]);
}

void importedWalls(Host host) {
    auto wall = MUST(primitive("quad",0));
    // The model origin is not the rectangle center.
    for (auto& v : wall.vertices) { v.x += 2.f; v.y -= 1.f; }
    Provider file{.model={wall.vertices,wall.indices}};
    host.context = &file;
    host.assetEpoch = [](void* p) noexcept { return static_cast<Provider*>(p)->version; };
    Meshes geometry(1);
    Snapshot scene(1);
    const MeshRenderer facade{{"facade.amesh"}};
    const RenderQuality quality{.occlusion=true};
    auto render = [&](auto setup) {
        scene.discard();
        auto& items = scene.shards.front().quads;
        geometry.camera(0,1,Camera3D{90},{});
        geometry.add(0,0,facade,Transform{.position={-16,8,-5},.scale={8,8,1}});
        geometry.add(0,1,facade,Transform{.position={-2,1,-12}});
        geometry.add(0,2,facade,Transform{.position={20,1,-12}});
        for (unsigned i=1; i<=3; ++i)
            items.push_back(Quad{.id=i,.color={1,1,1,1},.blend=MaterialBlend::Opaque});
        MUST(geometry.begin(host,scene,{},quality));
        setup(items.front());
        MUST(geometry.finish(host,scene,quality,true));
        geometry.filter(scene);
        CHECK(items.front().id == 1 && items.back().id == 3);
        return items.size();
    };
    auto unchanged = [](Quad&) {};
    CHECK(render(unchanged) == 2 && file.loads == 1);
    CHECK(render([](Quad& item){ item.state.wireframe=true; }) == 3);
    CHECK(render([](Quad& item){ item.blend=MaterialBlend::Alpha; }) == 3);
    CHECK(render([](Quad& item){ item.visibility=2; }) == 3);
    ShaderDraw shader{};
    CHECK(render([&](Quad& item){ item.shader=&shader; }) == 3);
    VertexStream stream{};
    CHECK(render([&](Quad& item){ item.mesh->stream=&stream; }) == 3);
    CHECK(file.loads == 1);
    // The same path and bounds no longer guarantee coverage after hot reload.
    const auto first = wall.indices[0];
    wall.indices[0] = wall.indices[1];
    ++file.version;
    CHECK(render(unchanged) == 3 && file.loads == 2);
    wall.indices[0] = first;
    ++file.version;
    CHECK(render(unchanged) == 2 && file.loads == 3);
}

void splitViews(Host host) {
    host.width = 800;
    host.height = 450;
    Meshes geometry(2);
    Snapshot frame(2);
    Materials materials(2);
    SplitPlan plan;
    std::shared_ptr<const FrameStyle> style;
    const RenderFrame::SplitViews split{.views = {{0, 0, 399, 450, 10}, {401, 0, 399, 450, 11}},
        .canvasWidth = 800, .canvasHeight = 450};
    GameFrame draw;
    draw.begin();
    draw.splitScreen(split.views, std::array{10u,11u}, 800, 450);
    CHECK(draw.fill(0, 0, 800, 450, 0xffffff));
    auto overlay = draw.frame();
    CHECK(!SplitPlan::select(&overlay, frame));
    draw.setLayer(0, DrawCommand::Layer::Canvas);
    CHECK(SplitPlan::select(&overlay, frame));
    const ScenePass passes[1]{};
    geometry.camera(0, 10, Camera3D{90, 2}, Transform{.position={1,0,5}}, {0, 1});
    // Explicit selection must work with lower priority on the same channel and worker.
    geometry.camera(0, 11, Camera3D{90, 1}, Transform{.position={-2,0,8}}, {0, 2});
    geometry.primitive(0, 0, "cube", {});
    frame.shards[0].quads.push_back(Quad{.id=7, .visibility=3});
    frame.shards[0].quads.push_back(Quad{.id=8, .xy={400,225}, .visibility=1});
    MUST(geometry.add(1, 0, 9, triangle(), {}));
    frame.shards[1].quads.push_back(Quad{.id=9, .visibility=2});
    const auto doubled = plan.begin(split, style, passes, frame, geometry, materials);
    CHECK(doubled.size() == 2 && style && style->graph);
    const auto& graph = *style->graph;
    CHECK(graph.slots == 3 && graph.nodes.size() == 4);
    CHECK(graph.nodes[0].extent.resolution[0] == 399 && graph.nodes[1].extent.resolution[1] == 450);
    const auto& combine = graph.nodes[2];
    CHECK(combine.selectiveTextures && combine.firstPass == 2 && combine.passCount == 1);
    CHECK(graph.inputSlot(combine, 0) == 0 && graph.inputSlot(combine, 1) == 1);
    CHECK(graph.nodes.back().kind == GraphKind::Fullscreen && graph.inputSlot(graph.nodes.back(), 0) == 2);
    MUST(geometry.resolve(host, frame, doubled));
    plan.present(split, frame, host);
    CHECK(frame.models.size() == 2 && frame.meshes.size() == 4);
    const auto& quads = frame.shards[0].quads;
    CHECK(quads[0].mesh->model == quads[2].mesh->model && quads[0].z == 5 && quads[2].z == 8);
    CHECK(std::abs(quads[1].xy[0] - 400) < .001f && std::abs(quads[1].xy[1] - 225) < .001f);
    geometry.filter(frame);
    const auto sorted = frame.collect();
    CHECK(sorted.size() == 6);
    for (const auto& q : sorted) {
        if (q.id == 8) CHECK(q.pass == 0);
        if (q.id == 9) CHECK(q.pass == 1);
    }
    CHECK(sorted[4].pass == 2 && sorted[4].renderTexture == 0 && sorted[4].xy[2] == 399);
    CHECK(sorted[5].pass == 2 && sorted[5].renderTexture == 1 && sorted[5].xy[0] == 401);
    frame.discard();
    geometry.primitive(0, 0, "cube", {});
    frame.shards[0].quads.push_back(Quad{.id=7});
    MUST(geometry.resolve(host, frame, passes));
    geometry.filter(frame);
    CHECK(frame.meshes.size() == 1 && frame.collect().size() == 1);
}

void invalidDrawables(Host host) {
    Meshes geometry(1);
    Snapshot frame(1);
    auto mesh = triangle();
    constexpr auto invalid = std::numeric_limits<float>::infinity();
    CHECK_ERROR(mesh.addVertex(0, 0, 0, invalid, 0));
    CHECK_ERROR(mesh.setVertex(3, 0, 0, 0, 0, 0));
    CHECK_ERROR(mesh.setVertex(0, invalid, 0, 0, 0, 0));
    CHECK_ERROR(mesh.setNormal(3, 1, 0, 0));
    CHECK_ERROR(mesh.setNormal(0, 0, 0, 0));
    CHECK_ERROR(mesh.setNormal(0, invalid, 0, 0));
    CHECK_ERROR(mesh.addTriangle(0, 1, 3));
    CHECK_ERROR(mesh.addTriangle(0, 0, 2));
    CHECK(mesh.vertices.size() == 3 && mesh.indices.size() == 3);
    mesh.space = "invalid";
    CHECK_ERROR(geometry.add(0, 0, 1, mesh, {}));
    mesh.space = "screen";
    mesh.indices.back() = 3;
    CHECK_ERROR(geometry.add(0, 0, 1, mesh, {}));
    mesh.indices.back() = 2;
    mesh.vertices.back().nx = invalid;
    CHECK_ERROR(geometry.add(0, 0, 1, mesh, {}));
    mesh.indices.pop_back();
    CHECK_ERROR(geometry.add(0, 0, 1, mesh, {}));
    mesh = triangle();
    mesh.shape = "cube";
    CHECK_ERROR(geometry.add(0, 0, 1, mesh, {}));
    CHECK_ERROR(mesh.addVertex(0, 0, 0, 0, 0));
    mesh.model.path = "file.obj";
    mesh.clear();
    CHECK(mesh.empty() && mesh.space == "screen");
    mesh.shape = "circle";
    mesh.width = 0;
    CHECK_ERROR(geometry.add(0, 0, 1, mesh, {}));
    mesh.width = 1;
    mesh.segments = 2;
    MUST(geometry.add(0, 0, 1, mesh, {}));
    frame.shards[0].quads.push_back(Quad{.id=1});
    CHECK_ERROR(geometry.resolve(host, frame));
    frame.discard();
    MUST(geometry.resolve(host, frame));
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--city") { city::report(); return 0; }
    gpuVisibilityPlans();
    saveScene({});
#if ALPHA_DOCUMENT_FORMATS
    saveScene("json");
    saveScene("cbor");
#endif
    Provider data;
    Host host{};
    host.context = &data;
    host.jobs.workerCount = 2;
    host.nextResourceVersion = [](void* p) noexcept { return ++static_cast<Provider*>(p)->version; };
    host.jobs.context = host.context;
    host.jobs.dispatch = [](void*, std::size_t count, ParallelTask task, void* arg, std::size_t) noexcept -> Status {
        for (std::size_t i = 0; i < count; ++i) task(arg, i);
        return {};
    };
    host.log = [](void* context, const char*) noexcept { ++static_cast<Provider*>(context)->logs; };
    host.loadAsset = [](void* context, const char*, const char* type, AssetView* out,
                        char* error, std::size_t size) noexcept {
        auto& data = *static_cast<Provider*>(context);
        ++data.loads;
        if (data.missing) {
            std::snprintf(error, size, "missing");
            return false;
        }
        *out = {type, sizeof(Model), alignof(Model), &data.model, data.version};
        return true;
    };

    Meshes geometry(2);
    Snapshot frame(2), published(2);
    const MeshRenderer mesh{{"mesh.obj"}};
    auto add = [&](unsigned worker, unsigned id, MaterialBlend blend, Vec3 pos) {
        auto& items = frame.shards[worker].quads;
        geometry.add(worker, items.size(), mesh, Transform{.position=pos, .scale={2, 1, 1}});
        items.push_back(Quad{.id=id, .blend=blend});
    };
    auto close = [](float a, float b) { return std::abs(a - b) < .0001f; };
    geometry.camera(0, 4, Camera3D{20, 1}, {});
    geometry.camera(1, 3, Camera3D{90, 1}, Transform{.position={1, 2, 7}});
    geometry.camera(0, 1, Camera3D{50, 0}, {});
    add(0, 1, MaterialBlend::Alpha, {0, 0, 3});
    add(1, 2, MaterialBlend::Opaque, {0, 0, 0});
    add(1, 3, MaterialBlend::Additive, {0, 0, -5});
    add(0, 4, MaterialBlend::Opaque, {3, 3, 2});
    frame.shards[1].quads.push_back(Quad{.z=-300, .id=5});
    MUST(geometry.resolve(host, frame));
    const auto sorted = frame.collect();
    CHECK(sorted.size() == 5 && sorted[0].id == 4 && sorted[1].id == 2 && sorted[2].id == 3);
    CHECK(sorted[3].id == 1 && sorted[4].id == 5 && !sorted[4].mesh);
    CHECK(data.loads == 1 && sorted[0].mesh->model == sorted[2].mesh->model);
    const auto constants = meshConstants(sorted[0], 800, 400);
    CHECK(close(constants.rowX[0], 1) && close(constants.rowX[3], 1));
    CHECK(close(constants.rowY[1], -1) && close(constants.rowY[3], -1));
    CHECK(close(constants.rowW[3], 5) && close(constants.rowW[2], -1));
    std::swap(frame, published);

    data.missing = true;
    for (unsigned i = 0; i < 2; ++i) {
        add(1, 1, MaterialBlend::Opaque, {0, 0, 0});
        MUST(geometry.resolve(host, frame));
        const auto& item = frame.collect().front();
        CHECK(item.mesh->model->version() == 10 && item.z == 5 && data.logs == 1);
    }
    data.missing = false;
    ++data.version;
    geometry.camera(0, 1, Camera3D{90}, Transform{.rotation={0, 90, 0}});
    add(0, 1, MaterialBlend::Opaque, {-8, 0, 0});
    MUST(geometry.resolve(host, frame));
    auto next = frame.collect();
    CHECK(next[0].mesh->model->version() == 11 && close(next[0].z, 8));
    CHECK(sorted[0].mesh->model->version() == 10);
    geometry.camera(0, 1, Camera3D{180}, {});
    add(0, 1, MaterialBlend::Opaque, {});
    CHECK_ERROR(geometry.resolve(host, frame));
    frame.discard();
    MUST(geometry.resolve(host, frame));
    CHECK(frame.meshes.empty() && frame.models.empty());
    data.missing = true;
    add(0, 1, MaterialBlend::Opaque, {});
    CHECK_ERROR(geometry.resolve(host, frame));

    data.missing = false;
    frame.discard();
    ScenePass views[4];
    views[1].channel = 6;
    views[2].channel = 7;
    views[3].camera = GraphCamera{.position = {0, 0, 15}};
    geometry.camera(1, 1, Camera3D{55, 8}, Transform{.position={0,0,11}}, {6, 2});
    geometry.camera(0, 3, Camera3D{55, 1}, Transform{.position={0,0,4}}, {0, 1});
    geometry.camera(0, 4, Camera3D{55, 8}, Transform{.position={0,0,8}}, {6, 3});
    for (unsigned view = 0; view < 4; ++view) {
        for (unsigned mask : {1u, 2u}) {
            add(0, mask + view * 10, MaterialBlend::Opaque, {});
            auto& q = frame.shards[0].quads.back();
            q.pass = view;
            q.visibility = mask;
        }
    }
    MUST(geometry.resolve(host, frame, views));
    geometry.filter(frame);
    auto visible = frame.collect();
    CHECK(visible.size() == 4);
    CHECK(visible[0].id == 1 && close(visible[0].z, 4));
    CHECK(visible[1].id == 12 && close(visible[1].z, 11));
    CHECK(visible[2].pass == 3 && close(visible[2].z, 15) && visible[3].pass == 3);
    frame.discard();
    add(0, 9, MaterialBlend::Opaque, {});
    MUST(geometry.resolve(host, frame, views));
    geometry.filter(frame);
    auto reset = frame.collect();
    CHECK(reset.size() == 1 && close(reset[0].z, 5));
    frame.discard();
    MeshLod lod{.medium={"coarse.obj"}, .distant={"low.obj"}, .mediumDistance=6, .distantDistance=10};
    CHECK(lod.valid());
    CHECK(lod.select(mesh.model, Vec3{}, Vec3{5,0,0}).path == "mesh.obj");
    CHECK(lod.select(mesh.model, Vec3{}, Vec3{6,0,0}).path == "coarse.obj");
    CHECK(lod.select(mesh.model, Vec3{}, Vec3{0,-6,8}).path == "low.obj");
    for (unsigned pass : {0u, 3u}) {
        auto& q = frame.shards[0].quads;
        geometry.add(0, q.size(), mesh, Transform{}, &lod);
        q.push_back(Quad{.id=1, .pass=pass});
    }
    MUST(geometry.resolve(host, frame, views));
    CHECK(frame.models.size() == 2);
    frame.discard();
    lod.radius = 1;
    const Transform outside{.position={0, 80, 0}};
    const auto loadsBefore = data.loads;
    geometry.add(0, 0, mesh, outside, &lod);
    frame.shards[0].quads.push_back(Quad{.id=21});
    MUST(geometry.resolve(host, frame));
    CHECK(frame.models.empty() && data.loads == loadsBefore);
    geometry.filter(frame);
    CHECK(frame.collect().empty());
    frame.discard();
    // A vertex shader can move a mesh into the view. Keep it until the
    // material is resolved and keep its original binding index.
    geometry.add(0, 0, mesh, outside, &lod);
    geometry.add(0, 1, mesh, outside, &lod, true);
    frame.shards[0].quads.push_back(Quad{.id=22});
    frame.shards[0].quads.push_back(Quad{.id=23});
    MUST(geometry.resolve(host, frame));
    CHECK(frame.models.size() == 1 && frame.shards[0].quads[1].mesh);
    geometry.filter(frame);
    CHECK(frame.shards[0].quads.size() == 1 && frame.shards[0].quads.front().id == 23);
    lod.distantDistance = 6;
    CHECK(!lod.valid());
    frame.discard();
    for (Vec3 position : {Vec3{}, Vec3{0,0,8}, Vec3{0,20,0}, Vec3{7,0,0}, Vec3{0,0,5}}) {
        auto& q = frame.shards[0].quads;
        geometry.primitive(0, q.size(), "cube", Transform{.position=position});
        q.push_back(Quad{.id=q.size()+1});
    }
    MUST(geometry.resolve(host, frame));
    cullMeshes(frame, 4.f);
    auto& visibleItems = frame.shards[0].quads;
    CHECK(visibleItems.size() == 3 && visibleItems[1].id == 4);
    cullMeshes(frame, 1.f);
    CHECK(visibleItems.size() == 2 && visibleItems[0].id == 1 && visibleItems[1].id == 5);
    CHECK(compatibleMeshes(visibleItems[0], visibleItems[1], 1, 1));
    CHECK(!compatibleMeshes(visibleItems[0], visibleItems[1], 1, 2));
    ++visibleItems[1].pass;
    CHECK(!compatibleMeshes(visibleItems[0], visibleItems[1], 1, 1));
    const auto pyramid = MUST(primitive("pyramid", 0));
    CHECK(pyramid.vertices.size() == 16 && pyramid.indices.size() == 18);
    drawables(host);
    meshLighting(host);
    groupInstances();
    sharedGeometry(host);
    cachedDrawables(host);
    automaticLod(host);
    importedLod(host);
    importedWalls(host);
    invalidDrawables(host);
    splitViews(host);
}
