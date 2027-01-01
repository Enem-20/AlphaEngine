#include "Check.hpp"
#include "../src/modules/renderer/Materials.hpp"
#include "../src/modules/renderer/SceneUniforms.hpp"
#include "../src/modules/renderer/FrameOverlay.hpp"
#include "opengl/TextureCache.hpp"
#include "opengl/DeferredDeletes.hpp"
#include "opengl/DrawList.hpp"
#include "OverlayFills.hpp"
#include "SpritePacking.hpp"
#include <chrono>
#include <limits>
#include <set>

using namespace Alpha::Engine;
using namespace Alpha::Engine::Render;

struct Store {
    Material atlas{.texture="first", .r=.5f, .offsetU=.25f, .scaleU=.5f,
                   .blend="additive", .filter="nearest"};
    Material replacement{.texture="second", .r=1.f};
    Texture first{}, second{};
    bool changed{}, missing{};
    unsigned loads{}, logs{}, tasks{};
    std::uint64_t epoch = 1;
    std::vector<OverlayQuad> overlay;
};

static void textureReuse() {
    struct Driver {
        mutable unsigned created{};
        mutable std::set<unsigned> live;
        bool reject{};
        Result<unsigned> upload(const Texture*, MaterialFilter, unsigned reuse) const {
            if (reuse) CHECK(live.contains(reuse));
            if (reject) return fail("Texture upload failed");
            if (!reuse) CHECK(live.insert(++created).second);
            return reuse ? reuse : created;
        }
        void deleteTextures(int count, const unsigned* id) const { CHECK(count == 1 && live.erase(*id)); }
    } gl;
    GL::TextureCache cache;
    std::chrono::steady_clock::time_point now{};
    constexpr auto nearest = MaterialFilter::Nearest;
    const Texture image{16, 16}, large{1024, 1024};
    auto draw = [&](unsigned version, MaterialFilter filter, bool shared = false, bool upload = true) {
        bool changed{};
        auto id = MUST(cache.resolve(gl, {TextureHandle{version}, filter}, &image, shared, changed, now));
        CHECK(changed == upload);
        return id;
    };
    auto retire = [&] { cache.collect(gl, now); cache.collect(gl, now); };
    const auto first = draw(1, nearest);
    const auto second = draw(2, nearest);
    CHECK(first != second);
    CHECK(cache.activeBytes() == 2 * 16 * 16 * 4 && !cache.cachedBytes());
    retire();
    CHECK(!cache.activeBytes() && cache.cachedBytes() == 2 * 16 * 16 * 4);
    CHECK(draw(1, nearest, true, false) == first);
    CHECK(cache.activeBytes() == 1024 && cache.cachedBytes() == 1024);
    CHECK(draw(3, MaterialFilter::Linear) != second);
    retire();
    CHECK(draw(4, nearest) == second);
    CHECK(draw(5, nearest) != first);
    cache.clear(gl);
    CHECK(gl.live.empty() && !cache.activeBytes() && !cache.cachedBytes());
    bool uploaded{};
    for (unsigned i = 1; i <= 6; ++i) MUST(cache.resolve(gl, {TextureHandle{i}, nearest}, &large, false, uploaded, now));
    retire();
    CHECK(gl.live.size() == 4);
    for (int i = 0; i < 119; ++i) cache.collect(gl, now);
    CHECK(gl.live.size() == 4);
    cache.collect(gl, now);
    CHECK(gl.live.empty());

    const auto older = draw(10, nearest);
    const auto exact = draw(11, nearest);
    retire();
    now += std::chrono::milliseconds(1999);
    CHECK(draw(11, nearest, false, false) == exact);
    retire();
    now += std::chrono::seconds(2);
    const auto fresh = draw(11, nearest);
    CHECK(fresh != exact && !gl.live.contains(older) && !gl.live.contains(exact));
    retire();
    now += std::chrono::seconds(3);
    CHECK(draw(12, nearest) != fresh && !gl.live.contains(fresh));
    retire();
    gl.reject = true;
    uploaded = false;
    auto failed = cache.resolve(gl, {TextureHandle{13}, nearest}, &image, false, uploaded, now);
    CHECK(!failed && failed.error() == "Texture upload failed" && !uploaded && gl.live.empty());
    gl.reject = false;
    const auto recovered = draw(13, nearest);
    CHECK(draw(13, nearest, false, false) == recovered);
    retire();
    now += std::chrono::seconds(2);
    cache.collect(gl, now);
    CHECK(gl.live.empty());

    unsigned calls{};
    auto idle = [&] {
        return cache.idle([&](auto collect) -> Status {
            ++calls;
            collect(gl);
            return {};
        }, now);
    };
    MUST(idle());
    CHECK(!calls);
    for (unsigned i = 1; i <= 6; ++i) MUST(cache.resolve(gl, {TextureHandle{i}, nearest}, &large, false, uploaded, now));
    cache.collect(gl, now);
    CHECK_ERROR(cache.idle([](auto) -> Status { return fail("No GL context"); }, now));
    CHECK(gl.live.size() == 6);
    MUST(idle());
    CHECK(calls == 1 && gl.live.size() == 4);
    now += std::chrono::milliseconds(1999);
    for (unsigned i = 0; i < 119; ++i) MUST(idle());
    CHECK(calls == 1 && gl.live.size() == 4);
    MUST(idle());
    CHECK(calls == 2 && gl.live.empty());
    const auto visible = draw(21, nearest, true);
    cache.collect(gl, now);
    MUST(idle());
    CHECK(draw(21, nearest, false, false) == visible);
    cache.collect(gl, now);
    MUST(idle());
    now += std::chrono::seconds(2);
    MUST(idle());
    MUST(idle());
    CHECK(calls == 5 && gl.live.empty());
}

static void deferredDeletes() {
    struct Driver {
        struct Programs {
            unsigned deleted{};
            void destroy(unsigned id) { CHECK(!deleted && id == 3); deleted = id; }
        } programs;
        struct Framebuffers {
            bool init(bool available) { return available; }
            void (*deleteStorage)(int, const unsigned*){};
        } framebuffers;
        bool profile{};
        unsigned buffers{}, textures{};
        void deleteBuffers(int count, const unsigned* ids) {
            CHECK(!buffers && count == 2 && ids[0] == 1 && ids[1] == 2);
            buffers = count;
        }
        void deleteTextures(int count, const unsigned* ids) {
            CHECK(!textures && count == 1 && *ids == 4);
            textures = count;
        }
    } gl;
    GL::DeferredDeletes pending;
    const unsigned buffers[]{1, 2}, texture = 4;
    pending.deleteBuffers(2, buffers);
    pending.program(3);
    pending.deleteTextures(1, &texture);
    pending.renderbuffer(5);
    CHECK(!pending.empty() && !gl.buffers && !gl.textures && !gl.programs.deleted);
    pending.flush(gl);
    CHECK(!pending.empty() && gl.buffers == 2 && gl.textures == 1 && gl.programs.deleted == 3);
    gl.profile = true;
    gl.framebuffers.deleteStorage = [](int count, const unsigned* ids) { CHECK(count == 1 && *ids == 5); };
    pending.flush(gl);
    CHECK(pending.empty());
    gl.framebuffers.deleteStorage = nullptr;
    pending.flush(gl);
}

static void overlayFills() {
    OverlayFills fills;
    std::array<std::uint8_t, 4 * 3 * 4> pixels{};
    pixels.fill(255);
    pixels[3] = 0;
    const Texture image{4, 3, pixels};
    auto load = [&](unsigned version) {
        return MUST(Asset<Texture>::take({Texture::assetType, sizeof(Texture), alignof(Texture), &image, version}));
    };
    auto atlas = load(1);
    std::array<Quad, 4> row{};
    for (auto& q : row) q.overlayWindow = 1;
    row.front().texture = row.back().texture = &atlas;
    row[1].color = {.75f, .5f, .25f, .5f};
    auto packed = row;
    fills.batch(packed);
    CHECK(packed[1].texture == &atlas && packed[2].texture == &atlas);
    CHECK(packed[1].color == row[1].color && packed[1].uv == std::array{.625f, .5f, 0.f, 0.f});
    GL::DrawList list;
    CHECK(list.append(packed, 0, std::array{1u}, nullptr, 0) == packed.size());
    const auto isolated = [&](auto edit) {
        auto items = row;
        edit(items);
        fills.batch(items);
        CHECK(!items[1].texture && !items[2].texture);
    };
    isolated([](auto& items) { items[0].overlayWindow = 0; });
    isolated([](auto& items) { items[3].overlayWindow = 2; });
    isolated([](auto& items) { items[2].renderTexture = 1; });
    ShaderDraw shader{};
    isolated([&](auto& items) { items[1].shader = &shader; });
    isolated([](auto& items) { items[2].blend = MaterialBlend::Additive; });
    // Reload the same handle without a fully opaque 3x3 patch.
    pixels.back() = 254;
    atlas = load(2);
    isolated([](auto&) {});
}

static void spritePacking() {
    SpritePacking packing;
    MeshDraw mesh{};
    std::array<Quad, 4> quads{};
    quads[1].mesh = &mesh;
    quads[2].triangle = true;
    quads[3].mesh = &mesh;
    auto batch = packing.pack(quads);
    CHECK(batch.revision && batch.instances.size() == 2);
    const auto first = batch.revision;
    Asset<Texture> texture;
    quads[0].texture = &texture;
    quads[1].color[0] = 1;
    CHECK(packing.pack(quads).revision == first);
    // Triangle UVs also occupy the last two position slots.
    quads[2].coordinates[5] = 255;
    batch = packing.pack(quads);
    CHECK(batch.revision != first && batch.instances[1].xy[7] == 1);
    CHECK(packing.pack(quads).revision == batch.revision);
    const auto shorter = packing.pack(std::span(quads).first(1));
    CHECK(shorter.revision != batch.revision && shorter.instances.size() == 1);
    CHECK(packing.pack(quads).revision != shorter.revision);
    quads[0].xy[0] = -0.f;
    CHECK(std::signbit(packing.pack(quads).instances[0].xy[0]));
}

static void spriteUploads() {
    std::array<Quad, 2> quads{};
    SpritePacking packing;
    SpriteUpload first, second;
    unsigned writes{};
    auto write = [&](auto items) {
        CHECK(items.size() == 2 && items.back().color == quads.back().color);
        ++writes;
    };
    first.update(packing.pack(quads), 0, write);
    second.update(packing.pack(quads), 0, write);
    first.update(packing.pack(quads), 0, write);
    CHECK(writes == 2);
    // Scene sprites move the UI portion in only one frame slot.
    first.update(packing.pack(quads), 64, write);
    second.update(packing.pack(quads), 0, write);
    CHECK(writes == 3);
    quads.back().color[0] = 1;
    first.update(packing.pack(quads), 64, write);
    second.update(packing.pack(quads), 0, write);
    CHECK(writes == 5);
    first.invalidate();
    first.update(packing.pack(quads), 64, write);
    CHECK(writes == 6);
}

static void spriteRuns() {
    std::array<Quad, 8> quads{};
    GL::DrawList list;
    const std::array<unsigned, 1> texture{7}, other{9};
    const auto split = [&](auto change) {
        list.clear();
        quads[3] = {};
        change(quads[3]);
        CHECK(list.append(quads, 0, texture, nullptr, 0) == 3);
        CHECK(list.ranges().size() == 1 && list.ranges().back().end == 3);
    };
    split([](auto& q) { q.triangle = true; });
    split([](auto& q) { q.filter = MaterialFilter::Nearest; });
    split([](auto& q) { q.overlayWindow = 2; });
    split([](auto& q) { q.renderTexture = 0; });
    split([](auto& q) { q.pass = 2; });
    split([](auto& q) { q.state.stencil = Compare::Equal; });
    ShaderDraw shader{};
    split([&](auto& q) { q.shader = &shader; });
    MeshDraw mesh{};
    split([&](auto& q) { q.mesh = &mesh; });
    Asset<Texture> image;
    split([&](auto& q) { q.texture = &image; });
    CHECK(list.append(quads, 3, other, nullptr, 0) == 4);
    CHECK(list.append(quads, 4, texture, nullptr, 0) == quads.size());
    CHECK(list.ranges().size() == 3 && list.ranges().back().end == quads.size());
}

static void sceneUniforms() {
    ShaderProgram program;
    program.fields = {{"sceneWorldX", ShaderKind::Vec4, 0}, {"sceneWorldY", ShaderKind::Vec4, 4},
                      {"sceneWorldZ", ShaderKind::Vec4, 8}, {"sceneEye", ShaderKind::Vec4, 12},
                      {"sceneInput_shadow", ShaderKind::Vec4, 16}};
    SceneUniforms bindings(&program);
    CHECK(bindings.active());
    std::array<std::uint32_t,20> storage{};
    ShaderDraw draw{&program,storage};
    SceneProjections views;
    views.viewport = {.scale=.5f, .x=.25f, .y=-.25f};
    views.main = SceneProjection::from({1, 2, 7}, {}, 90.f);
    // Object rotated a quarter turn about Z with non-uniform scale and a viewport offset.
    // rowW[2] contributes to both offset rows as well as the translation.
    MeshDraw mesh{nullptr, {0,-1.5f,-1,2}, {-1,0,1,-2.5f}, {0,0,-4,6}};
    Quad quad{.mesh=&mesh};
    ScenePass pass;
    pass.textures = {"lighting", "shadow"};
    bindings.apply(quad,draw,views,{&pass,1});
    const float expected[]{0,-3,0,2, 2,0,0,4, 0,0,4,1, 1,2,7,0, 1};
    for (unsigned i=0; i<std::size(expected); ++i)
        CHECK(std::abs(std::bit_cast<float>(storage[i])-expected[i]) < 1e-5f);
    CHECK(quad.renderTexture == 1);
    quad.renderTexture = 0;
    bindings.apply(quad,draw,views,{&pass,1});
    CHECK(!quad.renderTexture && !storage[16]);
    quad.renderTexture = UINT32_MAX;
    pass.textures.clear();
    bindings.apply(quad,draw,views,{&pass,1});
    CHECK(quad.renderTexture == UINT32_MAX && !storage[16]);
}

int main() {
    sceneUniforms();
    overlayFills();
    spritePacking();
    spriteUploads();
    spriteRuns();
    textureReuse();
    deferredDeletes();
    Store store;
    Host host{};
    host.context = &store;
    host.assetEpoch = [](void* ctx) noexcept { return static_cast<Store*>(ctx)->epoch; };
    host.log = [](void* ctx, const char*) noexcept { ++static_cast<Store*>(ctx)->logs; };
    host.jobs.context = host.context;
    host.jobs.dispatch = [](void* ctx, std::size_t n, ParallelTask task, void* data, std::size_t) noexcept -> Status {
        for (std::size_t i = 0; i < n; ++i) {
            ++static_cast<Store*>(ctx)->tasks;
            task(data, i);
        }
        return {};
    };
    host.loadAsset = [](void* ctx, const char* name, const char* type, AssetView* out,
                        char* error, std::size_t size) noexcept {
        auto& s = *static_cast<Store*>(ctx);
        ++s.loads;
        const std::string_view path = name;
        if (path == "atlas.mat") {
            *out = {type, sizeof(Material), alignof(Material), s.changed ? &s.replacement : &s.atlas, 1};
        } else if (!s.missing && (path == "first" || path == "second")) {
            *out = {type, sizeof(Texture), alignof(Texture), path == "first" ? &s.first : &s.second, 2};
        } else {
            std::snprintf(error, size, "missing");
            return false;
        }
        return true;
    };

    Materials materials(2);
    Snapshot scene(2), pending(2);
    const Material local{.source="atlas.mat", .r=.5f, .offsetU=.5f, .scaleU=-.5f};
    auto add = [&](unsigned worker, unsigned id, const Material& m) {
        auto& quads = scene.shards[worker].quads;
        auto& q = quads.emplace_back(Quad{0, id, {}, {.5f, 1, 1, 1}});
        MUST(materials.apply(worker, quads.size() - 1, q, m));
    };
    add(0, 2, Material{.source="atlas.mat", .blend="opaque", .filter="linear"});
    add(1, 1, local);
    add(1, 3, Material{.a=.25f});
    MUST(materials.resolve(host, scene));
    auto batch = scene.collect();
    CHECK(store.loads == 2 && batch.size() == 3);
    CHECK(batch[0].texture == batch[1].texture && batch[0].texture->get() == &store.first);
    CHECK(batch[0].color[0] == .125f && batch[0].uv == std::array{.5f, 0.f, -.25f, 1.f});
    CHECK(batch[0].blend == MaterialBlend::Additive && batch[0].filter == MaterialFilter::Nearest);
    CHECK(batch[1].blend == MaterialBlend::Opaque && batch[1].filter == MaterialFilter::Linear);
    CHECK(!batch[2].texture && batch[2].color[3] == .25f);
    std::swap(scene, pending);

    add(0, 1, Material{.source="atlas.mat", .r=.25f});
    MUST(materials.resolve(host, scene));
    CHECK(scene.collect().front().color[0] == .0625f && store.loads == 2);
    ++store.epoch;
    store.changed = store.missing = true;
    for (int frame = 0; frame < 2; ++frame) {
        add(0, 1, local);
        MUST(materials.resolve(host, scene));
        const auto& q = scene.collect().front();
        CHECK(q.texture->get() == &store.first && q.color == batch[0].color && store.logs == 1);
    }
    store.missing = false;
    add(0, 1, local);
    add(0, 2, Material{.source="atlas.mat", .texture="first"});
    MUST(materials.resolve(host, scene));
    const auto next = scene.collect();
    CHECK(store.tasks == 2 && next[0].texture->get() == &store.second && next[0].color[0] == .25f);
    CHECK(next[1].texture->get() == &store.first && batch[0].texture->get() == &store.first);
    auto repeat = [&](unsigned size) {
        add(0, 1, local);
        for (unsigned i = 1; i < size; ++i) add(1, i + 1, Material{.source="atlas.mat", .texture="first"});
        MUST(materials.resolve(host, scene));
        auto items = scene.collect();
        CHECK(items.size() == size && items[0].texture->get() == &store.second && items[1].texture->get() == &store.first);
    };
    repeat(2);
    CHECK(store.tasks == 2);
    add(0, 1, local);
    add(1, 2, Material{.source="atlas.mat", .texture="first"});
    scene.shards.back().quads.resize(1024);
    MUST(materials.resolve(host, scene));
    CHECK(store.tasks == 2 && scene.shards[0].quads.front().texture->get() == &store.second);
    scene.discard();
    repeat(1024);
    CHECK(store.tasks == 4);
    ++store.epoch;
    repeat(2);
    CHECK(store.tasks == 6);
    MUST(materials.resolve(host, scene));
    CHECK(scene.textures.empty());
    store.missing = true;
    add(0, 1, local);
    CHECK_ERROR(materials.resolve(host, scene));
    scene.discard();
    Quad q{};
    CHECK_ERROR(materials.apply(0, 0, q, Material{.a=-1.f}));
    CHECK_ERROR(materials.apply(0, 0, q, Material{.blend="invalid"}));
    CHECK_ERROR(materials.apply(0, 0, q, Material{.filter="invalid"}));
    CHECK_ERROR(materials.apply(0, 0, q, Material{.offsetV=std::numeric_limits<float>::infinity()}));

    store = {};
    host.overlay = [](void* ctx) noexcept -> std::span<const OverlayQuad> {
        return static_cast<Store*>(ctx)->overlay;
    };
    const std::string alias = "first";
    OverlayQuad glyph{.window=1, .x=5, .y=7, .width=8, .height=10, .u=.2f, .dv=.5f,
                      .color=0x4080c0ff, .texture="first"};
    auto second = glyph;
    second.texture = "second";
    auto fill = glyph;
    fill.texture = nullptr;
    fill.color = 0xff0000ff;
    store.overlay = {glyph, glyph, fill, glyph, second, glyph};
    store.overlay[1].texture = alias.c_str();
    store.overlay[5].window = 2;
    add(0, 3, Material{.texture="first"});
    MUST(materials.resolve(host, scene));
    auto ui = scene.collect();
    CHECK(store.loads == 2 && ui.size() == 7 && scene.textures.size() == 2);
    CHECK(ui[1].xy == std::array{5.f,7.f,13.f,7.f,13.f,17.f,5.f,17.f});
    CHECK(ui[1].color == std::array{64.f/255,128.f/255,192.f/255,1.f});
    CHECK(ui[1].uv == std::array{.2f,0.f,1.f,.5f} && ui[1].overlayWindow == 1);
    CHECK(ui[0].texture == ui[1].texture && ui[2].texture == ui[1].texture);
    CHECK(!ui[3].texture && ui[3].color == std::array{1.f,0.f,0.f,1.f});
    CHECK(ui[4].texture == ui[1].texture && ui[5].texture->get() == &store.second);
    CHECK(ui[6].texture == ui[1].texture && ui[6].overlayWindow == 2);
    const auto tasks = store.tasks;
    MUST(materials.resolve(host, scene));
    ui = scene.collect();
    CHECK(store.loads == 2 && store.tasks == tasks && ui.size() == 6);
    CHECK(ui[0].texture->get() == &store.first && ui[4].texture->get() == &store.second);

    ++store.epoch;
    store.missing = true;
    store.overlay = {glyph};
    MUST(materials.resolve(host, scene));
    CHECK(scene.collect()[0].texture->get() == &store.first && store.loads == 3 && store.logs == 1);
    store.missing = false;
    MUST(materials.resolve(host, scene));
    CHECK(scene.collect()[0].texture->get() == &store.first && store.loads == 4);
    store.overlay.front().u = std::numeric_limits<float>::infinity();
    add(0, 5, local);
    CHECK_ERROR(materials.resolve(host, scene));
    scene.discard();
    store.overlay = {fill};
    MUST(materials.resolve(host, scene));
    CHECK(scene.collect().size() == 1 && scene.textures.empty());

    Alpha::Engine::detail::WindowService windows{};
    windows.select = [](void*, bool) noexcept -> WindowId { return 7; };
    host.windowService = &windows;
    host.nextResourceVersion = [](void* ctx) noexcept { return ++static_cast<Store*>(ctx)->epoch; };
    store.overlay[0].window = 7;
    std::uint16_t pixels[]{0, pixel(0xff0000), pixel(0x00ff00), pixel(0x0000ff)};
    DrawCommand commands[2];
    FrameEncoder encoder(commands, 2);
    encoder.begin({pixels, 2, 2, 1});
    CHECK(encoder.fill(7, 8, 9, 10, 0x112233));
    CHECK(encoder.draw(Transform{.position={8,7,0}}, Sprite{1, 0, 1, 2, 2}));
    auto frame = encoder.frame();
    host.frame = &frame;
    FrameOverlay portable;
    MUST(portable.append(host, scene, materials));
    MUST(materials.resolve(host, scene));
    std::swap(scene, pending);
    auto shown = pending.collect();
    CHECK(shown.size() == 3 && shown[0].overlayWindow == 7 && shown[1].overlayWindow == 7);
    CHECK(shown[0].xy == std::array{7.f,8.f,16.f,8.f,16.f,18.f,7.f,18.f});
    CHECK(shown[0].color == std::array{17.f/255,34.f/255,51.f/255,1.f} && !shown[0].texture);
    CHECK(shown[1].uv == std::array{.5f,0.f,.5f,1.f} && shown[1].filter == MaterialFilter::Nearest);
    CHECK(shown[2].color == std::array{1.f,0.f,0.f,1.f});
    const auto* old = shown[1].texture;
    CHECK(old && old->version() >> 63);
    CHECK(std::ranges::equal((*old)->pixels, std::array{0,0,0,0, 255,0,0,255, 0,255,0,255, 0,0,255,255}));
    windows.count = [](void*) noexcept -> std::size_t { return 1; };
    MUST(portable.append(host, scene, materials, 2));
    MUST(materials.resolve(host, scene));
    auto filtered = scene.collect();
    CHECK(filtered.size() == 3 && filtered[1].texture == old);
    CHECK(!filtered[0].overlayWindow && filtered[0].pass == 2 && filtered[1].pass == 2);
    CHECK(filtered[2].overlayWindow == 7 && filtered[2].pass == UINT32_MAX);
    windows.count = [](void*) noexcept -> std::size_t { return 2; };
    MUST(portable.append(host, scene, materials, 2));
    CHECK(scene.collect()[1].overlayWindow == 7);
    {
        UI::Canvas target{.window = 9};
        auto& preview = commands[1];
        preview.layer = DrawCommand::Layer::Window;
        preview.surface.components = {&target, [](const void* p, const char* type) noexcept {
            return ComponentView{std::string_view(type) == UI::Canvas::type ? p : nullptr};
        }};
        MUST(portable.append(host, scene, materials, 2));
        auto separate = scene.collect();
        CHECK(separate.size() == 2 && separate[0].overlayWindow == 7);
        CHECK(separate[1].overlayWindow == 9 && separate[1].texture == old && separate[1].pass == UINT32_MAX);
        target.visible = false;
        MUST(portable.append(host, scene, materials));
        CHECK(scene.collect().size() == 1);
        preview.surface.components = {};
        CHECK_ERROR(portable.append(host, scene, materials));
        scene.discard();
        preview.layer = DrawCommand::Layer::Default;
    }
    {
        MeshDraw model{};
        auto& items = scene.shards.front().quads;
        items.push_back(Quad{.z = -4, .id = 41, .xy = {7, 8, 16, 8, 16, 18, 7, 18}, .pass = 1});
        items.push_back(Quad{.id = 42, .mesh = &model});
        DrawCommand layers[]{commands[1], commands[0], commands[0]};
        layers[0].layer = DrawCommand::Layer::Canvas;
        layers[1].layer = DrawCommand::Layer::Projected;
        auto mixed = frame;
        mixed.commands = layers;
        mixed.count = 3;
        host.frame = &mixed;
        ScenePass passes[2];
        passes[0].space = ScenePass::Space::World;
        passes[1].space = ScenePass::Space::Screen;
        MUST(portable.append(host, scene, materials, UINT32_MAX, passes));
        auto sorted = scene.collect();
        CHECK(sorted.size() == 5 && sorted[0].world() && sorted[0].id == 42);
        CHECK(sorted[1].pass == 1 && !sorted[1].overlayWindow && sorted[1].z < sorted[2].z);
        CHECK(sorted[2].id == 41 && sorted[3].texture == old && !sorted[3].overlayWindow);
        CHECK(sorted[4].overlayWindow == 7);
        WindowView view{.camera = {1, 2, 2}};
        std::vector<Quad> scratch;
        auto projected = view.project(sorted, scratch);
        CHECK(projected[1].xy == projected[2].xy && projected[1].xy[0] == 12 && projected[1].xy[1] == 12);
        CHECK(projected[3].xy[0] == 2 * (sorted[3].xy[0] - 1) && projected[4].xy == sorted[4].xy);
        host.frame = &frame;
    }
    pixels[1] = pixel(0);
    ++frame.atlas.revision;
    MUST(portable.append(host, scene, materials));
    const auto* fresh = scene.collect()[1].texture;
    CHECK(fresh && fresh->version() != old->version() && (*fresh)->pixels[4] == 0 && (*fresh)->pixels[7] == 255);
    CHECK((*old)->pixels[4] == 255 && (*old)->pixels[7] == 255);
    frame.atlas.width = 1;
    CHECK_ERROR(portable.append(host, scene, materials));
    scene.discard();
    frame.commands = nullptr;
    CHECK_ERROR(portable.append(host, scene, materials));

    store.overlay.clear();
    std::uint8_t rgba[]{10, 20, 30, 40, 50, 60, 70, 80};
    TexturePage extra{nullptr, 2, 1, 1, rgba};
    Material style{.a=.25f, .blend="additive", .filter="linear", .state=RasterState{.depth=Compare::Off}};
    DrawCommand items[]{commands[1], commands[1], commands[1]};
    items[1].surface.page = 1;
    items[1].surface.material = &style;
    items[1].h = 1;
    items[2] = items[1];
    items[2].u = 0;
    frame.atlas.width = 2;
    frame.commands = items;
    frame.count = 3;
    frame.pages = &extra;
    frame.pageCount = 1;
    const auto version = store.epoch;
    MUST(portable.append(host, scene, materials));
    MUST(materials.resolve(host, scene));
    auto multi = scene.collect();
    CHECK(multi.size() == 3 && store.epoch == version + 1);
    CHECK(multi[0].texture != multi[1].texture && multi[1].texture == multi[2].texture);
    CHECK(std::ranges::equal((*multi[1].texture)->pixels, rgba));
    CHECK(multi[1].blend == MaterialBlend::Additive && multi[1].filter == MaterialFilter::Linear);
    CHECK(multi[1].state.depth == Compare::Off && multi[1].color[3] == .25f);
    CHECK(multi[2].uv == std::array{0.f, 0.f, .5f, 1.f});
    const auto* shared = multi[1].texture;
    MUST(portable.append(host, scene, materials));
    MUST(materials.resolve(host, scene));
    CHECK(scene.collect()[1].texture == shared && store.epoch == version + 1);
    items[0].surface.page = 2;
    CHECK_ERROR(portable.append(host, scene, materials));
    items[0].surface.page = 0;
    frame.pages = nullptr;
    CHECK_ERROR(portable.append(host, scene, materials));
    frame.pages = &extra;
    style.filter = "unknown";
    CHECK_ERROR(portable.append(host, scene, materials));
    scene.discard();
    std::uint16_t wide[256]{};
    frame.atlas = {wide, 256, 1, 1};
    frame.count = 1;
    items[0].u = 0;
    items[0].w = 256;
    items[0].h = 1;
    MUST(portable.append(host, scene, materials));
    MUST(materials.resolve(host, scene));
    CHECK(scene.collect()[0].uv == std::array{0.f, 0.f, 1.f, 1.f});
    items[0].u = 1;
    CHECK_ERROR(portable.append(host, scene, materials));

    Snapshot stream(1);
    FrameOverlay overlay;
    DrawCommand sprite{.w = 2, .h = 1};
    RenderFrame view{extra, &sprite, 1};
    host.frame = &view;
    auto update = [&] {
        stream.discard();
        ++view.atlas.revision;
        MUST(overlay.append(host, stream, materials));
    };
    update();
    auto firstPage = stream.frameAtlases[0];
    const auto* buffer = (*firstPage)->pixels.data();
    rgba[0] = 101;
    update();
    auto secondPage = stream.frameAtlases[0];
    CHECK((*firstPage)->pixels[0] == 10 && (*secondPage)->pixels[0] == 101);
    CHECK(firstPage->version() != secondPage->version());
    firstPage.reset();
    rgba[0] = 202;
    update();
    CHECK((*secondPage)->pixels[0] == 101 && (*stream.frameAtlases[0])->pixels[0] == 202);
    CHECK((*stream.frameAtlases[0])->pixels.data() == buffer);
    std::weak_ptr<const Asset<Texture>> idle = stream.frameAtlases[0];
    std::weak_ptr<const Asset<Texture>> spare = secondPage;
    for (int i = 0; i < 60; ++i) {
        MUST(stream.consume([&](auto quads) -> Status {
            CHECK(quads.size() == 1 && quads[0].texture == idle.lock().get());
            return {};
        }));
        CHECK(idle.use_count() == 2);
        MUST(overlay.append(host, stream, materials));
    }
    CHECK(spare.use_count() == 1 && (*secondPage)->pixels[0] == 101);
    secondPage.reset();
    CHECK(spare.expired());
    view.count = 0;
    for (int i = 0; i < 120; ++i) update();
    CHECK(idle.expired());

    view.atlas = {pixels, 2, 2, 1};
    view.count = 1;
    update();
    idle = stream.frameAtlases[0];
    view.count = 0;
    for (int i = 0; i < 59; ++i) update();
    CHECK(!idle.expired());
    update();
    CHECK(idle.expired());
}
