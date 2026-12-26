#include "Check.hpp"
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/GameMesh.hpp>
#include <Alpha/Engine/GameUI.hpp>

using namespace Alpha::Engine;

static void boundedFrame() {
    GameFrame render;
    render.begin();
    const auto checkpoint = GameLimits::drawCommands - 1;
    for (unsigned i = 0; i < checkpoint; ++i) CHECK(render.fill(0, 0, 1, 1, i));
    GameScene<Transform, Rectangle> scene;
    for (unsigned i = 0; i < 2; ++i) {
        auto* object = scene.createObject();
        CHECK(object && object->addComponent<Rectangle>());
    }
    CHECK_ERROR(render.process(scene));
    CHECK(render.frame().count == checkpoint);
    UI::GameCanvas hud;
    auto* bar = hud.createObject();
    CHECK(bar && bar->addComponent(UI::RectTransform{}) && bar->addComponent(UI::ProgressBar{.value=.5f}));
    CHECK_ERROR(hud.frame(320, 240, {}, render));
    CHECK(render.frame().count == checkpoint);
    GameMeshRenderer meshes;
    const Vec3 vertices[]{{-1,-1,0}, {1,-1,0}, {0,1,0}};
    const unsigned triangles[]{0,1,2,0,1,2};
    MUST(meshes.begin(320, 240));
    MUST(meshes.draw({}, vertices, triangles));
    CHECK_ERROR(meshes.submit(render));
    CHECK(meshes.size() == 2 && render.frame().count == checkpoint);
    CHECK(render.fill(0, 0, 1, 1, 1) && !render.fill(0, 0, 1, 1, 1));
    for (unsigned i = 0; i < checkpoint; ++i) CHECK(render.frame().commands[i].color == i);
    render.begin();
    MUST(render.process(scene));
    MUST(hud.frame(320, 240, {}, render));
    MUST(meshes.submit(render));
    CHECK(render.frame().count == 6);
}

static void materialWidget() {
    GameFrame frame;
    UI::GameCanvas canvas;
    auto* button = canvas.createObject();
    CHECK(button && button->addComponent(UI::RectTransform{.width=48, .height=24}));
    CHECK(button->addComponent<UI::Button>() && button->addComponent(UI::Label{"A"}));
    auto* brush = button->addComponent(UI::Brush{"materials/hud.mat"});
    CHECK(brush);
    frame.begin();
    MUST(canvas.frame(320, 240, {}, frame));
    auto view = frame.frame();
    CHECK(view.count > 1 && view.commands[0].surface.material);
    CHECK(view.commands[0].surface.material->source == "materials/hud.mat");
    CHECK(!view.commands[1].surface.material);
    brush->material[0] = 0;
    frame.begin();
    MUST(canvas.frame(320, 240, {}, frame));
    CHECK(!frame.frame().commands[0].surface.material);
}

static void widgetRollback() {
    UI::GameCanvas ui;
    UI::GameCanvas::Journal old, pending;
    unsigned id{}, temporary{};
    MUST(ui.withRollback(old, [&]() -> Status {
        auto* widget = ui.createObject();
        CHECK(widget);
        id = widget->id();
        return {};
    }));
    auto* previous = ui.findObject(id);
    CHECK(previous);
    ui.setViewport({1, 2, 320, 240});
    CHECK_ERROR(ui.withRollback(pending, [&]() -> Status {
        ui.setViewport({0, 0, 640, 480});
        CHECK_ERROR(ui.frame(640, 480, {}, [](int, int, int, int, unsigned) { return true; }));
        CHECK(!ui.findObject(id) && !std::as_const(ui).findObject(id));
        CHECK(!ui.destroyObject(*previous));
        CHECK_ERROR(ui.destroyObject(id));
        auto* widget = ui.createObject();
        CHECK(widget);
        temporary = widget->id();
        CHECK(ui.findObject(temporary) == widget);
        return fail("Rejected");
    }));
    CHECK(ui.findObject(id) == previous && !ui.findObject(temporary));
    CHECK(ui.viewport().x == 1 && ui.viewport().width == 320);
    MUST(old.clear(ui));
    CHECK(!ui.size());
}

int main() {
    widgetRollback();
    materialWidget();
    if constexpr (!GameLimits::dynamic) {
        boundedFrame();
        return 0;
    }
    GameFrame render;
    render.begin();
    CHECK(!render.frame().count);
    for (unsigned i = 0; i < 16; ++i) CHECK(render.fill(0, 0, 2, 2, 0xabc000 + i));
    CHECK(render.submit(render.frame().commands[0]));
    CHECK(render.frame().count == 17 && render.frame().commands[16].color == 0xabc000);
    CHECK(render.frame(7).window == 7 && render.frame(7).commands == render.frame().commands && !render.frame().window);
    const std::uint16_t atlas[]{pixel(0xffffff)};
    render.begin({atlas, 1, 1, 1});
    CHECK(render.fill(0, 1, 2, 3, 0x123456));
    GameScene<Transform, Rectangle, Sprite> sprites;
    for (unsigned i = 0; i < 300; ++i) {
        auto* object = sprites.createObject();
        CHECK(object && object->addComponent<Rectangle>());
    }
    auto* item = sprites.createObject();
    CHECK(item);
    auto* sprite = item->addComponent(Sprite{0, 0, 2, 1});
    CHECK(sprite);
    CHECK_ERROR(render.process(sprites));
    CHECK(render.frame().count == 1 && render.frame().commands[0].color == 0x123456);
    CHECK(render.frame().atlas.pixels == atlas);
    sprite->w = 1;
    MUST(render.process(std::as_const(sprites)));
    CHECK(render.frame().count == 302 && render.frame().commands[301].textured());

    UI::GameCanvas hud;
    DrawCommand draws[1200];
    FrameEncoder encoder(draws, 1200);
    CHECK(encoder.frame(17).window == 17 && !encoder.frame().window);
    MUST(hud.frame(320, 240, {}, encoder));
    CHECK(!encoder.frame().count && !hud.size());
    auto* panel = hud.createObject();
    auto* control = hud.createObject();
    CHECK(panel && control);
    const auto parent = panel->id();
    CHECK(panel->addComponent(UI::RectTransform{.x=5, .y=7}));
    auto* rect = control->addComponent(UI::RectTransform{.parent=parent});
    auto* button = control->addComponent<UI::Button>();
    CHECK(rect && button && control->addComponent(UI::Label{"A"}));
    MUST(hud.frame(320, 240, {.activate=true}, encoder));
    CHECK(button->clicked && encoder.frame().count > 1);
    CHECK(draws[0].points[0].x == 5 && draws[0].points[0].y == 7);
    const auto count = encoder.frame().count;
    const auto id = control->id();
    for (unsigned i = 0; i < 1100; ++i) {
        auto* item = hud.createObject();
        CHECK(item && item->addComponent(UI::RectTransform{.parent=parent, .order=-1}));
        CHECK(item->addComponent(UI::Icon{.color=0x102030ff}));
    }
    CHECK(hud.findObject(id) == control && control->getComponent<UI::Button>() == button);
    CHECK(hud.size() == 1102 && control->getComponent<UI::RectTransform>() == rect);
    encoder.begin();
    MUST(hud.frame(320, 240, {}, encoder));
    CHECK(hud.focus() == id && !button->clicked && encoder.frame().count == count + 1100);
    CHECK(draws[0].color == 0x102030 && draws[1100].color == (button->highlight >> 8));
    CHECK(control->addComponent(UI::Icon{"missing"}));
    CHECK_ERROR(hud.frame(320, 240, {}, render));
    CHECK(render.frame().count == 302 && render.frame().commands[301].textured());
    CHECK(control->removeComponent<UI::Icon>());
    MUST(hud.frame(320, 240, {}, render));
    CHECK(render.frame().count == 302 + count + 1100 && render.frame().commands[302].color == 0x102030);
    CHECK(hud.destroyObject(*panel) && !hud.findObject(parent));
    auto* next = hud.createObject();
    CHECK(next && next->id() != parent && next->addComponent(UI::RectTransform{.x=13}));
    MUST(hud.frame(320, 240, {}, [](auto...) { return false; }));
    CHECK(!hud.focus());
    rect->parent = next->id();
    encoder.begin();
    MUST(hud.frame(320, 240, {}, encoder));
    CHECK(hud.focus() == id && encoder.frame().count == count && draws[0].points[0].x == 13);
    next->getComponent<UI::RectTransform>()->parent = id;
    CHECK_ERROR(hud.frame(320, 240, {}, encoder));

    GameMeshRenderer meshes;
    MUST(meshes.begin(320, 240));
    Vec3 vertices[520]{{-1,-1,0}, {1,-1,0}};
    vertices[519] = {0,1,0};
    const unsigned indices[]{0,1,519};
    for (unsigned i = 0; i < 1100; ++i)
        MUST(meshes.draw(Transform{.position={0,0,-float(i % 2)}, .rotation={}}, vertices, indices, i));
    const unsigned invalid[]{0,1,519,0,1,520};
    CHECK_ERROR(meshes.draw({}, vertices, invalid));
    FrameEncoder small(draws, 10);
    CHECK(small.fill(0, 0, 1, 1, 0x445566));
    CHECK_ERROR(small.process(sprites));
    CHECK(small.frame().count == 1 && draws[0].color == 0x445566);
    CHECK_ERROR(meshes.submit(small));
    CHECK(meshes.size() == 1100 && small.frame().count == 1 && draws[0].color == 0x445566);
    render.begin();
    MUST(meshes.submit(render));
    CHECK(render.frame().count == 1100 && !meshes.size());
    for (unsigned i = 0; i < 550; ++i)
        CHECK(render.frame().commands[i].color == i * 2 + 1 && render.frame().commands[i + 550].color == i * 2);

    using Shape = FixedMesh<3, 3>;
    GameScene<Transform, Camera3D, Shape> scene;
    const Shape shape{{{-1,-1,0},{1,-1,0},{0,1,0}}, {0,1,2}, 0x224488};
    for (unsigned i = 0; i < 400; ++i) {
        auto* object = scene.createObject();
        CHECK(object && object->addComponent(shape));
    }
    encoder.begin();
    MUST(meshes.process(scene, encoder, 320, 240));
    CHECK(encoder.frame().count == 400 && draws[399].color == shape.tint);
    MUST(meshes.process(scene, render, 320, 240));
    CHECK(render.frame().count == 1500 && render.frame().commands[1499].color == shape.tint);
}
