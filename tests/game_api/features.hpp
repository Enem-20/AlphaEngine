#pragma once

#include <Alpha/Engine/DialogueView.hpp>
#include <Alpha/Engine/Interaction2D.hpp>
#include <Alpha/Engine/LightField2D.hpp>
#include <Alpha/Engine/ShadowMap2D.hpp>
#include <Alpha/Engine/Motion2D.hpp>
#include <Alpha/Engine/FrameClock.hpp>
#include <Alpha/Engine/FixedVisibility2D.hpp>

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
    auto* open = sample({});
    CHECK(open[alpha(40, 15)] > 0 && open[alpha(40, 30)] > open[alpha(40, 50)]);
    CHECK(open[alpha(40, 50)] > 0 && open[alpha(60, 30)] == 0);
    auto* blocked = sample(screen);
    CHECK(blocked[alpha(40, 30)] > 0 && blocked[alpha(40, 50)] == 0);
}

inline void gameFeatures() {
    lightingFeatures();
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
