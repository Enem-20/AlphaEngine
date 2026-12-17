#include "Check.hpp"
#include "../src/modules/renderer/Materials.hpp"
#include "../src/modules/renderer/FrameOverlay.hpp"
#include <limits>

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

int main() {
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
}
