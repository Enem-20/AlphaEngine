#pragma once

#include <Alpha/Engine/DialogueView.hpp>
#include <Alpha/Engine/Interaction2D.hpp>
#include <Alpha/Engine/LightField2D.hpp>
#include <Alpha/Engine/ShadowMap2D.hpp>
#include <Alpha/Engine/SceneLights2D.hpp>
#include <Alpha/Engine/SpriteLighting2D.hpp>
#include <Alpha/Engine/LightShader2D.hpp>
#include <optional>
#include <Alpha/Engine/SceneStorage.hpp>
#include <Alpha/Engine/SpriteShadow2D.hpp>
#include <Alpha/Engine/Motion2D.hpp>
#include <Alpha/Engine/FrameClock.hpp>
#include <Alpha/Engine/FixedVisibility2D.hpp>

struct LightMaterialFixture {
    Alpha::Engine::Material material;
    unsigned revision{};
    mutable unsigned reads{};
    bool ready{};
    auto assetRevision() const { return revision; }
    auto& resources() const { return *this; }
    template<class T> auto load(const char*) const {
        ++reads;
        return ready ? std::optional<const T*>{&material} : std::nullopt;
    }
};

inline void checkLightMaterial() {
    LightMaterialFixture source;
    Alpha::Engine::LightShader2D shader;
    auto refresh = [&](bool enabled = true) {
        shader.select(source, enabled, 0, [](unsigned) { return "lighting.mat"; });
    };
    refresh();
    refresh();
    CHECK(shader.name().empty() && source.reads == 1);
    source.ready = true;
    source.material.shader = "first";
    ++source.revision;
    refresh();
    CHECK(shader.name() == "first");
    source.material.shader = "second";
    ++source.revision;
    refresh();
    refresh();
    CHECK(shader.name() == "second" && source.reads == 3);
    refresh(false);
    CHECK(shader.name().empty());
    refresh();
    CHECK(shader.name() == "second" && source.reads == 4);
}

inline void frameOwnershipFeatures() {
    using namespace Alpha::Engine;
    GameFrame result;
    std::weak_ptr<unsigned> retained;
    {
        GameFrame source, middle;
        source.begin();
        middle.begin();
        result.begin();
        auto token = std::make_shared<unsigned>(42);
        retained = token;
        source.retain(std::move(token));
        detail::GlowOverlay2D glow;
        auto* pixels = glow.begin(1, 1);
        pixels[3] = 64;
        auto page = glow.bind(source);
        CHECK(page);
        Material material;
        material.blend = "multiply";
        DrawCommand quad{};
        quad.w = quad.h = 1;
        quad.surface = {*page, source.style(std::move(material))};
        CHECK(source.submit(quad));
        CHECK(!result.batch([&]() -> Status {
            CHECK(result.append(source.frame()));
            return fail("rollback");
        }));
        CHECK(!result.frame().count && result.frame().retained.empty());
        CHECK(middle.append(source.frame()));
        source.begin();
        CHECK(result.append(middle.frame()));
        middle.begin();
        glow.add(0, 0, 10);
        CHECK(glow.page().rgba[3] == 74);
    }
    CHECK(!retained.expired());
    CHECK(result.frame().commands[0].surface.material->blend == "multiply");
    CHECK(result.frame().atlas.rgba[3] == 64);
    result.begin();
    CHECK(retained.expired());

    {
        detail::SightFog2D fog;
        fog.configure(1, .1f);
        fog.add({1, 0}, {.25f, 2});
        CameraProjection2D camera{{}, 4, 4};
        GameFrame source;
        source.begin();
        CHECK(fog.draw(source, {0, 0, 8, 8}, camera));
        CHECK(result.append(source.frame()));
        source.begin();
        fog.aim({3, 0});
        CHECK(fog.draw(source, {0, 0, 8, 8}, camera));
        CHECK(source.frame().atlas.rgba[31] == 0);
    }
    CHECK(result.frame().atlas.rgba[31] == 255);
    result.begin();

    const std::uint8_t pixel[4]{};
    TexturePage rgba{nullptr, 512, 320, 1, pixel};
    CHECK(rgba.valid());
    rgba.width = UINT16_MAX + 1u;
    CHECK(!rgba.valid());
    rgba.width = rgba.height = UINT16_MAX;
    CHECK(!rgba.valid());
}

inline void sightFogScanlines() {
    using namespace Alpha::Engine;
    // Compare the CPU scanlines to independent point queries. Exercise
    // axis-aligned rays, partial opacity and more boxes than the GPU limit.
    detail::SightFog2D fog;
    fog.configure(.87f, .5f);
    for (int i = 0; i < 69; ++i)
        fog.add({float(i * 13 % 35 - 17), float(i * 11 % 27 - 13)}, {.5f, .75f},
                i % 3 ? .65f : 1.f, i % 2 ? 1.5f : 0.f);
    for (Point2D eye : {Point2D{}, Point2D{3.5f, -2.25f}, Point2D{-19, 3}}) {
        fog.aim(eye);
        GameFrame frame;
        frame.begin();
        CHECK(fog.draw(frame, {0, 0, 159, 123}, {{}, 19.875f, 15.375f}));
        const auto* rgba = frame.frame().atlas.rgba;
        CHECK(rgba);
        for (unsigned y = 0; y < 123; ++y)
            for (unsigned x = 0; x < 159; ++x) {
                const Point2D p{x * .25f - 19.75f, 15.25f - y * .25f};
                CHECK(rgba[(y * 159 + x) * 4 + 3] == std::uint8_t(fog.darkness(p) * 255 + .5f));
            }
    }
}

inline void sightFogSectors() {
    using namespace Alpha::Engine;
    struct Box { Point2D low, high; };
    detail::SightFogSectors sectors;
    const std::array boxes{
        Box{{1,-1}, {2,1}}, Box{{-3,-2}, {-1,0}}, Box{{-.25f,1}, {.25f,2}},
        Box{{-1,-3}, {1,-2}}, Box{{1,1}, {2,2}}, Box{{-4,3}, {-3,4}}
    };
    CHECK(sectors.partition(boxes));
    for (int y = -16; y <= 16; ++y) {
        for (int x = -16; x <= 16; ++x) {
            const auto range = sectors.ranges[(x < 0) + 2 * (y < 0)];
            const bool horizontal = std::abs(x) >= std::abs(y);
            auto begin = sectors.indices.begin() + (horizontal ? range.start : range.diagonal);
            auto end = sectors.indices.begin() + (horizontal ? range.diagonal : range.end);
            for (unsigned i = 0; i < boxes.size(); ++i) {
                const auto& box = boxes[i];
                const auto count = std::count(begin, end, i);
                CHECK(count <= 1);
                for (int t = 1; t <= 32; ++t) {
                    const float u = x * t / 32.f, v = y * t / 32.f;
                    if (u >= box.low.x && u <= box.high.x && v >= box.low.y && v <= box.high.y)
                        CHECK(count == 1);
                }
            }
        }
    }
    CHECK(!sectors.partition(std::vector<Box>(20, {{1,-2},{2,2}})));
    CHECK(!sectors.partition(std::vector<Box>(64, boxes[0])));
    CHECK(sectors.partition(boxes));
}

inline void gpuLightingFeatures() {
    using namespace Alpha::Engine;
    sightFogScanlines();
    sightFogSectors();
    struct Provider {
        unsigned revision{};
        mutable unsigned checks{};
        bool available{true};
        unsigned spriteShaderRevision() const { return revision; }
        bool validateSpriteShader(const Material&) const { ++checks; return available; }
    } provider;
    CameraProjection2D camera{{}, 4, 4};
    struct Box { Point2D low, high; float opacity, falloffDistance; };
    std::vector<Box> boxes(64, {{1, -1}, {2, 1}, .5f, 2});
    detail::GpuSightFog2D<Provider> fog;
    fog.shader("fog.slang");
    auto prepare = [&] { return fog.prepare(provider, camera, {}, 1, .2f, boxes); };
    CHECK(prepare() && prepare() && provider.checks == 1);
    GameFrame frame;
    frame.begin();
    CHECK(fog.draw(frame, {0, 0, 32, 32}));
    CHECK(frame.frame().count == 1 && frame.frame().atlas.width == 1);
    boxes.push_back(boxes.front());
    CHECK(!prepare());
    boxes.resize(1);
    provider.available = false;
    ++provider.revision;
    CHECK(!prepare() && !prepare() && provider.checks == 2);
    provider.available = true;
    ++provider.revision;
    CHECK(prepare() && provider.checks == 3);

    detail::GpuLight2D gpu;
    detail::StaticLightGrid2D grid;
    detail::GlowOverlay2D overlay;
    Visibility2D shadows;
    shadows.cast({}, {}, 8);
    ViewLight2D eye;
    LightSource2D lamp;
    detail::LightExposure2D exposure{{}, nullptr, eye, lamp, shadows, {}, 1, {}};
    auto bake = [&] { grid.update(8, 8, camera, true, [](auto&) {}); };
    auto expose = [&] { return gpu.prepare(camera, exposure, 8, 8, grid, overlay); };
    bake();
    CHECK(!expose());
    CHECK(gpu.select({}, provider) && expose());
    auto version = overlay.page().revision;
    eye.direction = {1, 0};
    CHECK(expose() && overlay.page().revision == version);
    bake();
    CHECK(expose() && overlay.page().revision != version);
    frame.begin();
    CHECK(frame.bind(overlay.page()));
    CHECK(gpu.draw(frame, {{{0, 0}, {32, 0}, {32, 32}, {0, 32}}, 0xffffff, 0, 0, 8, 8}, 1));
    CHECK(frame.frame().count == 2);
    const auto first = frame.frame().commands[0].surface;
    const auto second = frame.frame().commands[1].surface;
    CHECK(first.components.context && first.components.context == second.components.context);
    CHECK(first.material->components.size() == 1 && second.material->components == first.material->components);
    const auto block = first.components.find(first.components.context, first.material->components.front().c_str());
    CHECK(block.count == 1 && std::string_view(block.fields[0].name) == "shadowRays");
    CHECK(first.components.count == 1);
    CHECK(!first.components.find(first.components.context, "other").instance);
    CHECK(expose() && gpu.draw(frame, {}, 1));
    CHECK(frame.frame().commands[2].surface.components.context == first.components.context);
    struct Clock {
        float frame{};
        float overlayFrame() const { return frame; }
    } clock;
    CHECK(overlay.prepare(clock) && !overlay.prepare(clock));
    ++clock.frame;
    CHECK(overlay.prepare(clock) && !overlay.prepare(clock));
    std::array<std::uint32_t, Visibility2D::rayCount * 4> data{};
    FieldBlock output{data.data(), Visibility2D::rayCount, 4, FieldKind::Float};
    FieldValue value{};
    value.block = &output;
    shadows.cast({}, {}, 5);
    CHECK(expose() && block.fields[0].read(block.instance, value));
    CHECK(std::bit_cast<float>(data[0]) == 8 && std::bit_cast<float>(data[1]) == 8);
    CHECK(gpu.draw(frame, {}, 2));
    const auto next = frame.frame().commands[4].surface.components;
    CHECK(next.context != first.components.context);
    const auto updated = next.find(next.context, first.material->components.front().c_str());
    CHECK(updated.fields[0].read(updated.instance, value));
    CHECK(std::bit_cast<float>(data[0]) == 5 && std::bit_cast<float>(data[1]) == 5);
    output.rows--;
    CHECK(!block.fields[0].read(block.instance, value));
    output.rows++;
    output.columns = 3;
    CHECK(!block.fields[0].read(block.instance, value));
    output.columns = 4;
    output.scalar = FieldKind::Int;
    CHECK(!block.fields[0].read(block.instance, value));
    detail::PackedFloat4Block<1> packed;
    CHECK(!packed.set(1, 1, 2, 3, 4));
    CHECK(!packed.set(0, 1, std::numeric_limits<float>::infinity(), 3, 4));
    auto paint = [](auto& region) {
        for (unsigned y = 0; y < region.rows; ++y)
            for (unsigned x = 0; x < region.cols; ++x) {
                auto p = region.point(x, y);
                region.at(x, y).scatter = 1 + p.x * .08f - p.y * .06f;
            }
    };
    grid.update(8, 8, camera, true, paint);
    CHECK(expose());
    version = overlay.page().revision;
    for (float x : {.25f, .5f, .999f, 1.f, 1.001f, .75f, -.125f, 0.f}) {
        camera.centre = {x, -.5f * x};
        grid.update(8, 8, camera, false, paint);
        CHECK(expose());
        const auto page = overlay.page();
        CHECK(page.width == 9 && page.height == 9);
        CHECK((page.revision != version) == (grid.refreshed() != 0));
        version = page.revision;
        frame.begin();
        CHECK(frame.bind(page));
        CHECK(gpu.draw(frame, {}, 0));
        const auto& params = frame.frame().commands[0].surface.material->parameters;
        auto uv = std::ranges::find(params, std::string_view{"lightGrid"}, &MaterialParameter::name);
        CHECK(uv != params.end() && uv->numbers[2] == 8 && uv->numbers[3] == 8);
        auto alpha = [&](unsigned i, unsigned j) { return page.rgba[4 * (j * page.width + i) + 3] / (255 * .36f); };
        for (unsigned j : {0u, 7u})
            for (unsigned i : {0u, 7u}) {
                float a = std::lerp(alpha(i, j), alpha(i + 1, j), uv->numbers[0]);
                float b = std::lerp(alpha(i, j + 1), alpha(i + 1, j + 1), uv->numbers[0]);
                CHECK(std::abs(std::lerp(a, b, uv->numbers[1]) - grid.sample(i, j).scatter) < .006f);
            }
    }
    grid.update(256, 160, camera, true, [](auto&) {});
    CHECK(gpu.prepare(camera, exposure, 256, 160, grid, overlay));
    CHECK(overlay.page().valid() && overlay.width() == 257 && overlay.height() == 161);
    CHECK(overlay.prepare(clock));
    bake();
    exposure.obstruction = &shadows;
    CHECK(!expose() && !gpu.active());
    exposure.obstruction = nullptr;
    CHECK(expose());
    provider.available = false;
    CHECK(!gpu.select({}, provider) && !expose());
}

inline void spriteLightingFeatures() {
    using namespace Alpha::Engine;
    static_assert(Levels::SceneStorage::accepts<"Actor">(GameLimits::objects + 1));
    static_assert(requires(SpriteBatch2D& batch, Runtime& runtime, UI::WidgetArea area) {
        batch.begin(runtime, area, 0);
    });
    SceneLights2D<2> field;
    SpriteLighting2D lighting;
    SpriteBatch2D batch;
    {
        using Binding = SpriteBatch2D::MaterialBinding;
        static_assert(sizeof(Binding) == sizeof(const Material*));
        SpriteBatch2D::Loader loader;
        SpriteBatch2D::Image image{};
        const auto missing = SpriteBatch2D::material(nullptr);
        CHECK(!loader.load(batch, missing, image) && !image);
        const auto source = Material::from(MaterialRef{"sprites/wall.mat"});
        const auto replacement = Material::textured(TextureRef{"sprites/wall.png"});
        CHECK(loader.load(batch, Binding{&source}, image) && image.source == &source);
        CHECK(batch.refresh(image, Binding{&replacement}) && image.source == &replacement);
        CHECK(batch.refresh(image, missing) && !image);
    }
    GameFrame frame;
    const CameraProjection2D camera{{}, 4, 4};
    const UI::WidgetArea area{0, 0, 32, 32};
    const Occluder2D wall{{1, 0}, {.1f, 1}};
    const auto bind = [&](float opacity) {
        field.clearObstacles();
        lighting.clear();
        lighting.configure(1, .1f);
        CHECK(lighting.bind(field, {}, &wall, true, [&] {
            return std::pair{false, SightMask2D{wall, opacity}};
        }));
        CHECK(field.configure(90, 10, 0, .4f));
        field.aim({}, {1, 0});
        lighting.aim({});
        frame.begin();
        CHECK(batch.begin(frame, area, 0));
        unsigned draws{};
        CHECK(lighting.begin(batch, area, camera, [&] { ++draws; return true; }));
        CHECK(draws == 1);
    };
    bind(.5f);
    CHECK(field.visible({1.5f, 0}));
    CHECK(lighting.tint({.8f, 0}, 0xffffff) == 0xffffff);
    auto partial = lighting.tint({1.5f, 0}, 0xffffff);
    CHECK(partial > 0 && partial < 0xffffff);
    bind(1);
    CHECK(!field.visible({1.5f, 0}));
    CHECK(lighting.tint({1.5f, 0}, 0xffffff) == 0);
    SpriteLighting2D::Surface surface;
    unsigned reads{};
    auto describe = [&] { ++reads; return SpriteSurface2D{}; };
    surface.refresh(true, true, describe);
    CHECK(lighting.draw(surface, {}, {}, {}, 0xffffff, [](unsigned) { return false; }));
    surface.refresh(false, false, describe);
    CHECK(reads == 1);
    CHECK(lighting.draw(surface, {}, {1.5f, 0}, {}, 0xffffff, [](unsigned color) { return color == 0; }));
    lighting.clear();
    CHECK(lighting.tint({1.5f, 0}, 0xffffff) == 0xffffff);
}

inline void indexedVisibility() {
    using namespace Alpha::Engine;
    std::vector<Occluder2D> obstacles;
    for (int i = 0; i < 512; ++i)
        obstacles.push_back({{float(i % 32) - 16, float(i / 32) - 8}, {.22f, .36f}});
    obstacles.push_back({{1, 0}, {.22f, .76f}});
    detail::LightCasters2D casters;
    auto compare = [&](float radius) {
        Visibility2D linear, indexed;
        Point2D origin{.25f, .05f};
        linear.cast(origin, obstacles, radius);
        casters.cast(indexed, origin, obstacles, radius);
        std::array<float, 4 * Visibility2D::rayCount> data{};
        unsigned k{};
        linear.forEachRay([&](float limit, float clear, Point2D point) {
            for (float v : {limit, clear, point.x, point.y}) data[k++] = v;
        });
        k = 0;
        indexed.forEachRay([&](float limit, float clear, Point2D point) {
            for (float v : {limit, clear, point.x, point.y}) CHECK(v == data[k++]);
        });
    };
    std::array<LightSource2D,128> lights{};
    for (auto& light : lights) light.radius = 1.5f;
    casters.prepare(obstacles, lights);
    compare(1.5f);
    compare(100);
    obstacles.front().centre = {.75f, .3f};
    casters.prepare(obstacles, lights);
    compare(1.5f);
    obstacles.resize(2);
    casters.prepare(obstacles, lights);
    compare(3);
}

inline void parallelLighting(Alpha::Engine::Runtime& runtime) {
    using namespace Alpha::Engine;
    const CameraProjection2D camera{{.25f, -.5f}, 6, 4};
    const LightSource2D lamp{{-2, 1}, 1, .8f, .6f, 2, 1, 4};
    const Occluder2D wall{{1, 0}, {.1f, 1}};
    const LightShaft2D beam{{0, 2}, 0, 4, .5f, 1, 0xffffff, 1};
    Visibility2D shadows;
    shadows.cast(lamp.position, {&wall, 1}, 8);
    ShadowMap2D cpu, parallel;
    // Odd sizes force the last band to handle a partial range.
    for (auto* map : {&cpu, &parallel})
        map->bake(193, 137, camera, {.08f, .1f, .2f}, {&lamp, 1}, {&wall, 1}, .84f, {&beam, 1});
    ViewLight2D view{{1, 0}, .5f, 8, 2};
    GameFrame reference, result;
    for (bool rotate : {false, true}) {
        if (rotate) view.direction = {0, -1};
        cpu.exposeDirectional({}, view, lamp, shadows, 1, rotate);
        parallel.exposeDirectional({}, view, lamp, shadows, 1, rotate, {.95f, .18f}, &runtime.jobs());
        reference.begin();
        result.begin();
        CHECK(cpu.draw(reference, 3, 5) && parallel.draw(result, 3, 5));
        const auto& a = reference.frame();
        const auto& b = result.frame();
        CHECK(a.atlas.width == 193 && a.atlas.height == 137);
        CHECK(a.atlas.width == b.atlas.width && a.atlas.height == b.atlas.height);
        CHECK(std::equal(a.atlas.rgba, a.atlas.rgba + 193 * 137 * 4, b.atlas.rgba));
        CHECK(a.count == 2 && a.count == b.count);
        const auto& u = a.commands[1];
        const auto& v = b.commands[1];
        CHECK(u.u == v.u && u.v == v.v && u.w == v.w && u.h == v.h);
        for (unsigned i = 0; i < 4; ++i)
            CHECK(u.points[i].x == v.points[i].x && u.points[i].y == v.points[i].y);
    }
}

inline void lightFootprints() {
    using namespace Alpha::Engine;
    // Compare clipped scanlines against the original all-lights-per-pixel evaluation.
    const Point2D polygon[]{{-2, -1}, {2, -.5f}, {0, .25f}, {2, 1}, {-1, 1}};
    const unsigned short tiles[]{0, 255, 0};
    const HeightField2D terrain{0, 0, 3, 1, tiles};
    const LightSource2D sources[]{
        {{-1, 0}, .2f, .7f, .6f, .6f, .2f, 1.45f},
        {{1, -.5f}, 1, .3f, .5f, .5f, 0, .1f, {}, -1, polygon},
        {{0, .5f}, .5f, .6f, .4f, .9f, .3f, 5, {1, 0}, .35f},
        {{12, 8}, 1, 1, 1, 2, 0, 1},
    };
    for (const auto& source : sources)
        for (int y = -12; y <= 12; ++y)
            for (int x = -12; x <= 12; ++x) {
                const auto p = source.position + Point2D{x * .25f, y * .25f};
                CHECK(source.sampleUnobstructed(p) == source.sample(p, {}));
            }
    LightField2D light;
    // Check both neighbours of every rounding boundary, including the
    // first one where a floating point half-step addition can round up.
    for (unsigned level = 0; level < 8; ++level) {
        const float tie = (2 * level + 1) / 16.f;
        for (float value : {-1.f, std::nextafter(tie, 0.f), tie, std::nextafter(tie, 1.f), 2.f}) {
            const auto image = light.render(1, 1, {{}, 1, 1}, {value, value, value}, {}, {}, 0);
            const int expected = int(255 * std::clamp(std::round(value * 8) / 8, 0.f, 1.f));
            CHECK(image.rgba[0] == expected && image.rgba[1] == expected &&
                  image.rgba[2] == expected && image.rgba[3] == 255);
        }
    }
    constexpr unsigned w = 83, h = 51;
    constexpr Vec3 ambient{.16f, .05f, .09f};
    for (float half : {4.f, -4.f, 0.f}) {
        const CameraProjection2D camera{{.25f, -.25f}, half, 3};
        const auto image = light.render(w, h, camera, ambient, sources, terrain, 0);
        for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w; ++x) {
            const Point2D point{camera.centre.x + half * ((2 * x + 1.f) / w - 1),
                                camera.centre.y + camera.halfHeight * (1 - (2 * y + 1.f) / h)};
            auto c = ambient;
            for (const auto& lamp : sources) {
                const auto energy = lamp.sample(point, terrain);
                c.x += lamp.r * energy;
                c.y += lamp.g * energy;
                c.z += lamp.b * energy;
            }
            auto channel = [](float v) { return int(255 * std::clamp(std::round(v * 8) / 8, 0.f, 1.f)); };
            const auto* pixel = image.rgba + (y * w + x) * 4;
            CHECK(pixel[0] == channel(c.x) && pixel[1] == channel(c.y) && pixel[2] == channel(c.z) && pixel[3] == 255);
        }
    }
}

inline void lightingFeatures() {
    using namespace Alpha::Engine;
    lightFootprints();
    indexedVisibility();
    Visibility2D sight;
    Occluder2D wall[]{{{1, 0}, {.1f, 1}}};
    ViewLight2D view{{1, 0}, .5f, 8, 2};
    auto exposure = [&](Point2D point) {
        auto distance = point.length();
        return view.exposure(sight, point, distance, view.proximity(distance));
    };
    sight.cast({}, {}, 8);
    CHECK(exposure({3, 0}) == 1);
    CHECK(exposure({-3, 0}) == 0);
    CHECK(exposure({8, 0}) == 0);
    CHECK(exposure({7, 0}) > 0 && exposure({7, 0}) < 1);
    CHECK(exposure({1.5f, 2.6f}) > 0 && exposure({1.5f, 2.6f}) < 1);
    CHECK(exposure({1.5f, 0}) > 0);
    sight.cast({}, wall, 8);
    CHECK(exposure({1.5f, 0}) == 0);
    CHECK(exposure({3, 0}) == 0);
    CHECK(exposure({.5f, 0}) == 1);

    const Occluder2D post[]{{{2, 0}, {.1f, .6f}}};
    Visibility2D shadow;
    shadow.cast({}, post, 12);
    CHECK(shadow.transmission({1, 0}, .24f, .02f) == 1);
    CHECK(shadow.transmission({1.875f, 0}, .24f, .1f) == 1);
    CHECK(shadow.transmission({1.925f, 0}, .24f, .1f) < 1);
    CHECK(shadow.transmission({6, 0}, .24f, .02f) == 0);
    CHECK(shadow.transmission({6, 6}, .24f, .02f) == 1);
    auto penumbra = [&](float distance) {
        int partial = 0;
        const float edge = distance * .6f / 1.9f;
        for (int step = -80; step <= 80; ++step) {
            const float shade = shadow.transmission({distance, edge + step * .01f}, .24f, .02f);
            partial += shade > .02f && shade < .98f;
        }
        return partial;
    };
    CHECK(penumbra(2.2f) > 0);
    CHECK(penumbra(6) > penumbra(2.2f));

    for (float sign : {-1.f, 1.f}) {
        const Occluder2D oblique[]{{{4 * sign, sign}, {.5f, .1f}}};
        shadow.cast({}, oblique, 12);
        for (float y : {.87f, .89f, .899f}) {
            Point2D before{4.1f * sign, y * sign};
            CHECK(shadow.transmission(before, .18f, .1f) == 1);
            CHECK(shadow.filtered(before, .16f) == 1);
        }
        CHECK(shadow.transmission({4.8f * sign, 1.02f * sign}, .18f, .1f) < .5f);
        shadow.cast({}, {}, 12);
        CHECK(shadow.transmission({4.8f * sign, 1.02f * sign}, .18f, .1f) == 1);
    }

    Visibility2D openSight;
    openSight.cast({}, {}, 8);
    LightSource2D unlitLantern;
    unlitLantern.intensity = 0;
    const detail::Irradiance2D lampSample{{.4f, .2f, .1f}, .25f};
    auto checkExposure = [&]<bool Shader>() {
        const detail::LightExposure2D directional{sight.origin, nullptr, view, unlitLantern, shadow, {}, 1, {}};
        const detail::LightExposure2D unobstructed{openSight.origin, &openSight, view, unlitLantern, shadow, {}, 1, {}};
        const detail::LightExposure2D obstructed{sight.origin, &sight, view, unlitLantern, shadow, {}, 1, {}};
        std::array<std::uint8_t, 4> directLight{}, openLight{}, blockedLight{};
        directional.shade<Shader>(lampSample, {3, 0}, 1, .1f, directLight.data());
        unobstructed.shade<Shader>(lampSample, {3, 0}, 1, .1f, openLight.data());
        obstructed.shade<Shader>(lampSample, {3, 0}, 1, .1f, blockedLight.data());
        CHECK(directLight == openLight && directLight[0] > blockedLight[0]);
        // Compare packed color conversion with the portable path, including
        // dark pixels, saturated highlights and unaligned texture destinations.
        std::array<std::uint8_t, 6> encoded{0xa5, 0, 0, 0, 0, 0x5a};
        for (int i = 0; i <= 512; ++i) {
            const float t = i / 256.f;
            const Vec3 base{t * t, t - .5f, .7f * t};
            directional.encodeScalar(Shader, base, t * .1f, .36f, .5f, .91f, t, directLight.data());
            directional.encode(Shader, base, t * .1f, .36f, .5f, .91f, t, encoded.data() + 1);
            CHECK(encoded.front() == 0xa5 && encoded.back() == 0x5a);
            CHECK(std::equal(directLight.begin(), directLight.end(), encoded.begin() + 1));
        }
    };
    checkExposure.operator()<false>();
    checkExposure.operator()<true>();

    std::array<std::uint8_t, 8 * 4 * 4> pixels{};
    for (unsigned y = 0; y < 4; ++y)
        for (unsigned x = 0; x < 8; ++x)
            if ((x < 4 && (x == 0 || y == 3)) || (x == 7 && y == 1))
                pixels[(y * 8 + x) * 4 + 3] = 255;
    Texture texture{8, 4, {pixels.data(), pixels.size()}};
    const auto firstFrame = SpriteShadow2D::make(texture, 0, 0, .5f, 1);
    const auto secondFrame = SpriteShadow2D::make(texture, .5f, 0, .5f, 1);
    CHECK(firstFrame && secondFrame);
    auto matchesPixels = [&](const SpriteShadow2D& frame, unsigned start, bool mirror) {
        std::vector<Occluder2D> shape;
        frame.place(shape, {8, 4}, {4, 4}, mirror);
        for (unsigned y = 0; y < 4; ++y)
            for (unsigned x = 0; x < 4; ++x) {
                const Point2D sample{6.5f + x, 5.5f - y};
                const bool opaque = std::ranges::any_of(shape, [&](const Occluder2D& patch) {
                    auto d = sample - patch.centre;
                    return std::abs(d.x) < patch.half.x && std::abs(d.y) < patch.half.y;
                });
                CHECK(opaque == (pixels[(y * 8 + start + (mirror ? 3 - x : x)) * 4 + 3] != 0));
            }
    };
    matchesPixels(*firstFrame, 0, false);
    matchesPixels(*secondFrame, 4, true);

    constexpr unsigned side = 1024;
    std::vector<std::uint8_t> fragmented(side * side * 4);
    for (unsigned y = 0; y < side; ++y)
        for (unsigned x = 0; x < side / 2; ++x)
            if ((x + y) % 2) fragmented[(y * side + x) * 4 + 3] = 255;
    const auto reduced = SpriteShadow2D::make({side, side, {fragmented.data(), fragmented.size()}}, 0, 0, 1, 1);
    CHECK(reduced);
    std::vector<Occluder2D> reducedShape;
    reduced->place(reducedShape, {}, {2, 2}, true);
    CHECK(!reducedShape.empty() && reducedShape.size() <= SpriteShadow2D::maxPatches);
    CHECK(std::ranges::all_of(reducedShape, [](const auto& patch) { return patch.centre.x - patch.half.x >= 0; }));

    ShadowMap2D map;
    LightShaft2D beam{{0, 2}, 0, 4, .5f, 1, 0xffffff, 1};
    CHECK(beam.valid());
    LightShaft2D invalid = beam;
    invalid.drop = 0;
    CHECK(!invalid.valid());
    Occluder2D screen[]{{{0, 0}, {1, .2f}}};
    CameraProjection2D camera{{}, 4, 4};
    GameFrame frame;
    auto sample = [&](std::span<const Occluder2D> blockers) {
        map.bake(80, 80, camera, {}, {}, blockers, .84f, {&beam, 1});
        map.expose(sight, view, {{}, 1, 1, 1, 0}, sight);
        frame.begin();
        CHECK(map.draw(frame, 0, 0));
        return frame.frame().atlas.rgba;
    };
    auto alpha = [](int x, int y) { return (y * 80 + x) * 4 + 3; };
    CHECK(map.scatterAt({}) == 0);
    auto* open = sample({});
    CHECK(map.scatterAt({0, -1}) > 0);
    CHECK(map.scatterAt({-4.1f, 0}) == 0 && map.scatterAt({0, -4}) == 0);
    CHECK(open[alpha(40, 15)] > 0 && open[alpha(40, 30)] > open[alpha(40, 50)]);
    CHECK(open[alpha(40, 50)] > 0 && open[alpha(60, 30)] == 0);
    CHECK(open[alpha(40, 30)] > open[alpha(48, 30)] && open[alpha(48, 30)] > 0);
    CHECK(open[alpha(40, 52) - 1] > open[alpha(40, 44) - 1]);
    CHECK(open[alpha(40, 60)] == 0);
    const auto halo = open[alpha(48, 30)];
    auto* blocked = sample(screen);
    CHECK(blocked[alpha(40, 30)] > 0 && blocked[alpha(40, 50)] == 0);
    CHECK(blocked[alpha(48, 50)] == 0);
    CHECK(map.scatterAt({0, -1}) == 0);
    CHECK(sample({})[alpha(48, 30)] == halo);
    invalid = beam;
    invalid.sections = 0;
    CHECK(!invalid.valid());
    invalid.sections = invalid.section = 3;
    CHECK(!invalid.valid());
    for (float slope : {-1.f, 1.f}) {
        beam.slope = slope;
        beam.halfWidth = .15f;
        beam.apertureHeight = 0;
        const Point2D high{2.5f * slope, 1.5f};
        sample({});
        CHECK(map.scatterAt(high) == 0);
        beam.apertureHeight = 2.5f;
        sample({});
        CHECK(map.scatterAt(high) > .1f);
        CHECK(map.scatterAt({2.5f * slope, 3.f}) == 0);
        const Occluder2D post[]{{{1.5f * slope, 2.5f}, {.35f, .35f}}};
        sample(post);
        CHECK(map.scatterAt(high) == 0);

        LightShaft2D panes[3];
        for (unsigned short i = 0; i < 3; ++i)
            panes[i] = {{-slope + (i - 1) * .45f, 2}, slope, 4, .15f, 1, 0xffffff, 3, i, 3};
        map.bake(160, 160, camera, {}, {}, {}, .84f, panes);
        auto light = [&](float x) { return map.scatterAt({slope * x, 1.5f}); };
        CHECK(light(-.45f) > .5f && light(1) > .5f && light(2.45f) > .5f);
        CHECK(light(.275f) < .3f && light(1.725f) < .3f);
    }
    beam = {{0, 2}, 0, 4, .5f, 1, 0xffffff, 1};
    auto* initial = sample({});
    auto index = alpha(40, 30);
    auto original = initial[index];
    CHECK(original > 0 && original < 255);
    map.glow().add(40, 30, 8);
    map.glow().add(40, 30, 15);
    CHECK(map.glow().page().rgba[index] == std::min(255, original + 23));
    CHECK(initial[index] == original);
    map.clearOverlay();
    CHECK(map.glow().page().rgba[index] == original);
    CHECK(initial[index] == original);

    ViewLight2D rotated = view;
    rotated.direction = {0, -1};
    LightSource2D off{{}, 1, 1, 1, 0};
    map.expose(sight, rotated, off, sight, 1, true);
    auto* current = map.glow().page().rgba;
    std::vector<std::uint8_t> partial(current, current + 80 * 80 * 4);
    map.expose(sight, rotated, off, sight);
    CHECK(std::equal(partial.begin(), partial.end(), map.glow().page().rgba));

    CameraProjection2D moving{{}, 4, 4};
    auto slide = [&](Point2D centre, unsigned refreshed) {
        moving.centre = centre;
        map.update(64, 64, moving, {}, screen, {&beam, 1}, false);
        CHECK(map.refreshedSamples() == refreshed);
    };
    slide({}, 65 * 65);
    slide({.0625f, 0}, 0);
    slide({.125f, 0}, 65);
    for (Point2D centre : {Point2D{.25f, .125f}, Point2D{.125f, 0}, Point2D{-.125f, .25f}}) {
        slide(centre, centre.x < 0 ? 256 : 129);
        ShadowMap2D fresh;
        fresh.bake(64, 64, moving, {}, {}, screen, .84f, {&beam, 1});
        for (int y = -32; y < 32; ++y)
            for (int x = -32; x < 32; ++x) {
                auto at = centre + Point2D{(x + .5f) / 8, (y + .5f) / 8};
                CHECK(std::abs(map.scatterAt(at) - fresh.scatterAt(at)) < .0001f);
            }
    }
    slide({20, 10}, 65 * 65);
    moving.halfWidth = 3;
    slide({20, 10}, 65 * 65);

    struct Style {
        float red;
        Vec3 ambient() const { return {red, 0, 0}; }
        float lanternStrength() const { return 0; }
        float time{};
    };
    SceneLights2D<4> field;
    SpriteBatch2D batch;
    UI::WidgetArea area{0, 0, 80, 80};
    CHECK(field.load(batch, 105, 10, 2, .36f));
    auto background = [&](float red) {
        frame.begin();
        CHECK(batch.begin(frame, area, 0));
        CHECK(field.draw(batch, area, camera, {}, Style{red}, [] { return true; }));
        auto page = frame.frame().atlas;
        return page.rgba[(page.height / 2 * page.width + page.width / 2) * 4];
    };
    auto dark = background(.05f);
    CHECK(background(.8f) > dark);
    auto revision = frame.frame().atlas.revision;
    background(.8f);
    CHECK(frame.frame().atlas.revision == revision);
}

inline void gameFeatures() {
    frameOwnershipFeatures();
    checkLightMaterial();
    gpuLightingFeatures();
    lightingFeatures();
    spriteLightingFeatures();
    using namespace Alpha::Engine;
    FixedVisibility2D<4> sight;
    CHECK(sight.add({2, 0}, {1, 1}));
    CHECK(sight.add({0, -2}, {1, 1}));
    CHECK(sight.add({-3, 3}, {1, 1}));
    CHECK(sight.add({12, 8}, {1, 1}));
    const FixedVisibility2D<4>::Delta rays[]{{512, 0}, {0, -512}, {-512, 512}, {0, 0}, {-128, 0}, {128, 128}};
    int fractions[6];
    for (int x = -4; x <= 4; ++x) {
        sight.move({float(x), 0});
        sight.fractions14(rays, fractions);
        for (unsigned i = 0; i < 6; ++i)
            CHECK(fractions[i] / 16384.f == sight.fraction({rays[i].x / 128.f, rays[i].y / 128.f}));
    }
    constexpr auto en =
        R"({"characters":[{"id":"a","name":"A"}],"nodes":[{"id":"intro","characterId":"a","sentences":["Yes"],"options":[{"id":"end","text":"Go"}]},{"id":"end","characterId":"a","sentences":["Done"],"options":[]}]})";
    constexpr auto ru =
        R"({"characters":[{"id":"a","name":"А"}],"nodes":[{"id":"intro","characterId":"a","sentences":["Да"],"options":[{"id":"end","text":"Дальше"}]},{"id":"end","characterId":"a","sentences":["Готово"],"options":[]}]})";
    Dialogue dialogue;
    CHECK(!dialogue.start());
    CHECK(dialogue.prepare("intro", {{"en", en}, {"ru", ru}, {"alt", en}}));
    CHECK(dialogue.start() && dialogue.choices() == 1);
    CHECK(dialogue.language("ru") && dialogue.text() == "Да");
    CHECK(!dialogue.prepare("intro", {{"ru", en}, {"ru", ru}}));
    CHECK(!dialogue.prepare("missing", {{"ru", ru}}));
    dialogue.advance();
    CHECK(dialogue.text() == "Готово" && !dialogue.choices());
    dialogue.switchLanguage();
    CHECK(dialogue.text() == "Done" && dialogue.language() == "alt");
    dialogue.advance();
    CHECK(!dialogue.active() && dialogue.text().empty());
    UI::WidgetLayout layout;
    CHECK(layout.load(R"({"$pixelScale":1,"label":{"fontSize":36,"minFontSize":18,"wrapText":false}})"));
    CHECK(layout.scale(.5f) == 1 && layout["label"].minFontSize == 18 && !layout["label"].wrapText);
    CHECK(!layout.load(R"({"$pixelScale":0,"label":{}})"));
    CHECK(!layout.load(R"({"label":{"minFontSize":25,"fontSize":12}})"));
    CHECK(layout.load(R"({"image":{"sprite":"ui/atlas.png","spriteSize":[64,32]}})"));
    CHECK(layout.scale(.5f) == .5f);
    CHECK(!layout.load(R"({"self":{"parent":"self"}})"));
    CHECK(!layout.load(R"({"bad":{"spriteSize":[32,32],"border":[4,0,29,0]}})"));
    GameFrame frame;
    frame.begin();
    {
        UI::BitmapFont font;
        UI::WidgetCanvas canvas(frame, {0, 0, 400, 300}, font);
        canvas.draw(layout);
        CHECK(canvas.ok);
    }
    auto commands = frame.frame();
    CHECK(commands.count == 1 && commands.commands[0].surface.material);
    CHECK(commands.commands[0].surface.material->texture == "ui/atlas.png");
    constexpr CurveKey keys[]{{0, 0, 0, 0}, {1, 1, 0, 0}};
    constexpr SpriteKey frames[]{{0, 5}, {.5f, 7}};
    CHECK(sampleCurve(keys, .5f) == .5f && spriteFrame(frames, .75f, 1) == 7 &&
          spriteFrame(frames, 1, 1) == 5);
    constexpr Point2D path[]{{0, 0}, {0, 2}};
    PathFollower2D follower;
    follower.start(path);
    follower.update(path, 2, .5f);
    CHECK(follower.position.y == 1);
    Physics::Interaction2D contacts;
    int selected = -1;
    auto notify = [&](int, int current) { selected = current; };
    contacts.contact(3, 8);
    contacts.contact(4, 2);
    contacts.resolve(Physics::Interaction2D::Mode::Closest, notify);
    CHECK(selected == 4);
    contacts.resolve(Physics::Interaction2D::Mode::First, notify);
    CHECK(selected == -1);
    const unsigned short cells[]{0, 255, 0};
    HeightField2D wall{0, 0, 3, 1, cells};
    CHECK(wall.occluded({.5f, .5f}, {2.5f, .5f}));
    CHECK(!wall.occluded({.1f, .1f}, {.7f, .3f}));
    LightField2D light;
    CameraProjection2D camera;
    CHECK((camera.centre.lerp({8, -4}, .25f) == Point2D{2, -1}));
    CHECK((camera.project({12, 8}, 10, 20, 240, 160) == Point2D{250, 20}));
    CHECK((camera.projectAt({0, 0}, 1, 0, 0, 10, 20, 240, 160) == Point2D{130, 100}));
    LightSource2D bulb[1]{};
    Point2D polygon[]{{0, 0}, {1, 0}, {0, 1}};
    bulb[0].polygon = polygon;
    auto draw = [&] { return light.render(1280, 800, camera, {}, bulb, wall); };
    auto first = draw();
    CHECK(first.valid() && draw().revision == first.revision);
    camera.centre.x = 1;
    auto moved = draw();
    CHECK(moved.revision != first.revision);
    polygon[2].y = 2;
    CHECK(draw().revision != moved.revision);
    auto last = draw();
    bulb[0].intensity *= 2;
    CHECK(draw().revision != last.revision);
    FrameClock clock;
    CHECK(clock.tick() == 1.f / 60 && clock.tick(true) == 1.f / 60);
}
