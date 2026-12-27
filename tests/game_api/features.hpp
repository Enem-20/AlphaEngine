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

inline void spriteLightingFeatures() {
    using namespace Alpha::Engine;
    static_assert(Levels::SceneStorage::accepts<"Actor">(GameLimits::objects + 1));
    static_assert(requires(SpriteBatch2D& batch, Runtime& runtime, UI::WidgetArea area) {
        batch.begin(runtime, area, 0);
    });
    SceneLights2D<2> field;
    SpriteLighting2D lighting;
    SpriteBatch2D batch;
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

inline void lightingFeatures() {
    using namespace Alpha::Engine;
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
    CHECK(initial[index] > original);
    map.clearOverlay();
    CHECK(initial[index] == original);

    ViewLight2D rotated = view;
    rotated.direction = {0, -1};
    LightSource2D off{{}, 1, 1, 1, 0};
    map.expose(sight, rotated, off, sight, 1, true);
    std::vector<std::uint8_t> partial(initial, initial + 80 * 80 * 4);
    map.expose(sight, rotated, off, sight);
    CHECK(std::equal(partial.begin(), partial.end(), initial));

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
    checkLightMaterial();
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
