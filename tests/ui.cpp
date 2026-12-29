#include "Check.hpp"
#include "../src/engine/graphics/WindowRegistry.hpp"
#include <Alpha/Engine/Module.hpp>
#include <Alpha/Engine/UI.hpp>
#include <map>
#include <string_view>
#include <vector>

using namespace Alpha::Engine;
using namespace Alpha::Engine::UI;

extern "C" const Module* alphaModule() noexcept;

namespace {
struct Widget {
    std::uint64_t id;
    bool active = true;
    std::map<std::string_view, void*> data;
    template<class... C>
    Widget(std::uint64_t id, C&... components) : id(id), data{{C::type, &components}...} {}
};

struct Fixture {
    std::atomic_bool quit{};
    detail::WindowRegistry registry{quit};
    std::vector<OverlayQuad> quads;
    std::string error;
    std::string descriptor;
    std::uint64_t revision{1};
    int reads{};
    Host host{
        .context = this,
        .jobs = {.dispatch = [](void*, std::size_t count, ParallelTask task, void* state, std::size_t) noexcept -> Status {
            for (std::size_t i = 0; i < count; ++i) task(state, i);
            return {};
        }, .index = [](void*) noexcept -> std::size_t { return 0; }},
        .width = 640, .height = 360,
        .reportError = [](void* ctx, const char* message) noexcept { static_cast<Fixture*>(ctx)->error = message; },
        .windowService = &registry.service,
        .submitOverlay = [](void* ctx, std::span<const OverlayQuad> batch) noexcept {
            auto& quads = static_cast<Fixture*>(ctx)->quads;
            quads.insert(quads.end(), batch.begin(), batch.end());
        }
    };
    const Module* module = alphaModule();
    void* state{};
    WindowId primary{}, secondary{};

    explicit Fixture(bool headless = false) {
        host.headless = headless;
        registry.connect("Main", 640, 360, PresentMode::Immediate, false);
        auto main = MUST(host.windows().main());
        primary = main.id();
        secondary = MUST(host.windows().create("Other", 320, 180)).id();
        MUST(main.setCamera(50, 80, 3));
        registry.service.drain(&registry, [](void*, const detail::WindowEdit&) noexcept {}, nullptr);
        CHECK(module && module->phase == Phase::Layout && module->process && module->update);
        state = module->create(&host);
        CHECK(state && error.empty());
    }
    ~Fixture() { module->destroy(state); }

    void input(WindowId id, PointerState pointer, bool focused = true, int key = 0) {
        detail::WindowInput keys;
        if (key) keys.down[key] = keys.pressed[key] = true;
        const bool main = id == primary;
        pointer.drawableWidth = main ? 1280 : 320;
        pointer.drawableHeight = main ? 720 : 180;
        registry.service.publishWithPointer(&registry, id, nullptr, main ? 640 : 320, main ? 360 : 180,
                                            focused, 1, keys, pointer, {});
    }

    void frame(std::vector<Widget> widgets, bool expectError = false) {
        quads.clear();
        error.clear();
        Transform transform{};
        for (auto& widget : widgets) {
            Object object{widget.id, "widget", &transform, &widget,
                [](void* ctx, const char* name, std::size_t, std::size_t) noexcept -> void* {
                    auto& fields = static_cast<Widget*>(ctx)->data;
                    auto it = fields.find(name);
                    return it == fields.end() ? nullptr : it->second;
                }};
            object.active = widget.active;
            module->process(state, &object, 1.f / 60);
        }
        module->update(state, 1.f / 60);
        CHECK(error.empty() != expectError);
    }
};

void layout() {
    Fixture ui;
    ui.input(ui.primary, {});
    Canvas canvas{.referenceWidth = 320, .referenceHeight = 240};
    RectTransform parent{.parent = 1, .anchorX = .5f, .anchorY = .5f, .pivotX = .5f, .pivotY = .5f,
                         .x = 4, .y = -2, .width = 100, .height = 40};
    Image panel{.color = 0x778899ff};
    RectTransform child{.parent = 2, .anchorX = 1, .anchorY = .5f, .pivotX = .5f, .pivotY = .5f,
                        .x = 10, .width = 10, .height = 10, .relativeWidth = .5f, .order = 1};
    ProgressBar bar{.value = .25f};
    auto draw = [&](bool error = false) { ui.frame({{3, child, bar}, {2, parent, panel}, {1, canvas}}, error); };
    draw();
    CHECK(ui.quads.size() == 3);
    auto submit = ui.host.submitOverlay;
    ui.host.submitOverlay = nullptr;
    draw(true);
    CHECK(ui.error == "Missing UI overlay service");
    ui.host.submitOverlay = submit;
    draw();
    const auto& background = ui.quads[0];
    CHECK(background.window == ui.primary && background.color == panel.color);
    CHECK(background.x == 502 && background.y == 294 && background.width == 300 && background.height == 120);
    const auto& track = ui.quads[1];
    CHECK(track.color == bar.track && track.x == 742 && track.y == 339);
    CHECK(track.width == 180 && track.height == 30);
    CHECK(ui.quads[2].color == bar.fill && ui.quads[2].x == track.x && ui.quads[2].width == 45);
    parent.clipChildren = true;
    draw();
    CHECK(ui.quads.size() == 3 && ui.quads[1].width == 60 && ui.quads[2].width == 45);
    parent.visible = false;
    draw();
    CHECK(ui.quads.empty());
    parent.visible = true;
    child.parent = 999;
    draw();
    CHECK(ui.quads.size() == 1 && ui.quads.front().color == panel.color);
    child.parent = 2;
    parent.parent = 3;
    draw(true);
    parent.parent = 1;
    draw();
    CHECK(ui.quads.size() == 3);
}

void retained() {
    Fixture ui;
    ui.descriptor =
        "info size=10\n"
        "common lineHeight=10 scaleW=20 scaleH=10 pages=1\n"
        "page id=0 file=\"font.png\"\n"
        "chars count=2\n"
        "char id=65 x=0 y=0 width=4 height=10 xoffset=0 yoffset=0 xadvance=4 page=0\n"
        "char id=66 x=4 y=0 width=8 height=10 xoffset=0 yoffset=0 xadvance=8 page=0\n";
    ui.host.assetEpoch = [](void* ctx) noexcept { return static_cast<Fixture*>(ctx)->revision; };
    ui.host.readResource = [](void* ctx, const char*, Receive receive, void* user) noexcept {
        auto& f = *static_cast<Fixture*>(ctx);
        ++f.reads;
        receive(user, f.descriptor.data(), f.descriptor.size(), f.revision);
        return true;
    };
    Canvas canvas{.referenceWidth=1280, .referenceHeight=720};
    RectTransform parent{.parent=1, .x=20, .width=12, .height=10, .clipChildren=true};
    RectTransform child{.parent=2, .width=16, .height=10};
    Button button;
    Text text{"A", 10, 0xffffffff, "left"};
    auto draw = [&](bool error = false) {
        ui.frame({{3, child, button, text}, {2, parent}, {1, canvas}}, error);
    };
    ui.input(ui.primary, {});
    draw();
    CHECK(ui.quads.size() == 2 && ui.quads.back().x == 20 && ui.quads.back().width == 4);
    Button replacement;
    auto copy = text;
    ui.input(ui.primary, {.x=21, .y=1, .inside=true});
    ui.frame({{1, canvas}, {2, parent}, {3, child, replacement, copy}});
    CHECK(replacement.hovered && !button.hovered && ui.quads.front().color == replacement.highlight);
    CHECK(ui.reads == 1 && ui.quads.back().width == 4);

    text.text = "BB";
    text.color = 0xfe1200ff;
    draw();
    CHECK(ui.quads.size() == 3 && ui.quads[1].width == 8 && ui.quads.back().width == 4);
    CHECK(ui.quads.back().color == text.color && ui.quads.back().du == .2f);
    text.cellWidth = 6.75f;
    draw();
    CHECK(ui.quads.size() == 3 && ui.quads.back().x == 27 && ui.quads.back().width == 5);
    text.cellWidth = 0;
    draw();
    CHECK(ui.quads.size() == 3 && ui.quads.back().x == 28 && ui.quads.back().width == 4);
    text.text = "B";
    text.align = "right";
    draw();
    CHECK(ui.quads.back().x == 28 && ui.quads.back().width == 4);
    text.align = "left";
    text.size = 5;
    text.font = "other/custom.fnt";
    draw();
    CHECK(ui.reads == 2 && ui.quads.back().width == 4 && ui.quads.back().height == 5);
    CHECK(std::string_view(ui.quads.back().texture) == "other/font.png");

    ui.registry.service.publishWithPointer(&ui.registry, ui.primary, nullptr, 640, 360, true, 1, {},
        {.drawableWidth=640, .drawableHeight=360}, {});
    draw();
    CHECK(ui.quads.back().x == 10 && ui.quads.back().width == 2);
    ui.descriptor.replace(ui.descriptor.find("font.png"), 8, "new.png");
    ++ui.revision;
    draw();
    CHECK(ui.reads == 3 && std::string_view(ui.quads.back().texture) == "other/new.png");
    text.text = "\xc0\x80";
    draw(true);
    CHECK(ui.quads.empty());
    text.text = "B";
    draw();
    CHECK(ui.quads.size() == 2 && ui.quads.back().width == 2);
    text.text.clear();
    draw();
    CHECK(ui.quads.size() == 1);
    ui.frame({});
    CHECK(ui.quads.empty());
}

void clipping() {
    Fixture ui;
    RectTransform parent{.x = 100, .y = 100, .width = 40, .height = 40, .clipChildren = true};
    RectTransform child{.parent = 2, .x = -20, .y = -40, .width = 80, .height = 80};
    Button button;
    Image picture{.texture = "icon.png"};
    auto draw = [&] { ui.frame({{1, child, picture, button}, {2, parent}}); };
    ui.input(ui.primary, {.x = 95, .y = 120, .inside = true});
    draw();
    CHECK(!button.hovered && ui.quads.size() == 1);
    const auto& q = ui.quads.front();
    CHECK(q.texture && std::string_view(q.texture) == picture.texture);
    CHECK(q.x == 100 && q.y == 100 && q.width == 40 && q.height == 40);
    CHECK(q.u == .25f && q.v == .5f && q.du == .5f && q.dv == .5f);
    parent.clipChildren = false;
    draw();
    CHECK(button.hovered && ui.quads.size() == 1 && ui.quads.front().width == 80);
}

void slider() {
    Fixture ui;
    RectTransform rect{.x = 10, .y = 10, .width = 200, .height = 30};
    Slider control{.value = .5f, .step = .25f};
    auto draw = [&](PointerState pointer, int key = 0) {
        ui.input(ui.primary, pointer, true, key);
        ui.frame({{1, rect, control}});
    };
    draw({.x = 60, .y = 20, .down = true, .pressed = true, .inside = true});
    CHECK(control.value == .25f && ui.quads.size() == 3 && ui.quads[1].width == 50);
    draw({.x = 300, .y = 80, .down = true, .inside = true});
    CHECK(control.value == 1);
    draw({.x = 300, .y = 80, .released = true, .inside = true});
    draw({}, 80);
    CHECK(control.value == .75f);
    draw({}, 79);
    CHECK(control.value == 1);
    control.interactable = false;
    draw({.x = 30, .y = 20, .down = true, .pressed = true, .inside = true}, 80);
    CHECK(control.value == 1);
}

void interaction() {
    Fixture ui;
    Canvas other{.window = ui.secondary};
    RectTransform a{.x = 20, .y = 20, .width = 80, .height = 40, .order = 2};
    auto b = a, c = a;
    b.order = 1;
    c.parent = 4;
    Button top, bottom, side;
    auto draw = [&] { ui.frame({{1, a, top}, {2, b, bottom}, {3, c, side}, {4, other}}); };
    const PointerState over{.x = 30, .y = 30, .inside = true};
    const PointerState press{.x = 30, .y = 30, .down = true, .pressed = true, .inside = true};
    const PointerState release{.x = 30, .y = 30, .released = true, .inside = true};
    ui.input(ui.secondary, {}, false);
    auto frame = [&](PointerState input, bool focused = true, int key = 0) {
        ui.input(ui.primary, input, focused, key);
        draw();
    };
    frame(over);
    CHECK(top.hovered && !bottom.hovered && !side.hovered);
    std::vector<std::uint32_t> colors;
    for (auto& q : ui.quads) if (q.window == ui.primary) colors.push_back(q.color);
    CHECK(colors == std::vector<std::uint32_t>{bottom.normal, top.highlight});
    frame(press);
    CHECK(top.pressed && !bottom.pressed && !top.clicked);
    b.x = 140;
    frame({.x = 150, .y = 40, .down = true, .inside = true});
    CHECK(bottom.hovered && top.pressed && !bottom.pressed);
    frame({.x = 150, .y = 40, .released = true, .inside = true});
    CHECK(!top.pressed && !top.clicked && !bottom.clicked);
    frame(press);
    frame(release);
    CHECK(top.clicked && !top.pressed && !bottom.clicked && !side.clicked);
    frame(over);
    CHECK(!top.clicked);
    frame({.x = 30, .y = 30, .pressed = true, .released = true, .inside = true});
    CHECK(top.clicked && !top.pressed);
    Widget inactive{1, a, top};
    inactive.active = false;
    ui.frame({inactive});
    CHECK(!top.clicked && !top.hovered && ui.quads.empty());
    frame({.x = 150, .y = 40, .pressed = true, .released = true, .inside = true,
        .pressX = 30, .pressY = 30, .releaseX = 150, .releaseY = 40,
        .hasEdgePositions = true, .pressInside = true, .releaseInside = true});
    CHECK(!top.clicked && !bottom.clicked);
    frame(press);
    frame({.x = 150, .y = 40, .down = true, .pressed = true, .released = true, .inside = true,
        .pressX = 150, .pressY = 40, .releaseX = 30, .releaseY = 30,
        .hasEdgePositions = true, .pressInside = true, .releaseInside = true});
    CHECK(top.clicked && bottom.pressed && !bottom.clicked);
    ++ui.host.sceneRevision;
    frame({.x = 150, .y = 40, .released = true, .inside = true});
    CHECK(!bottom.clicked);
    frame(press);
    frame({}, false);
    frame(release);
    CHECK(!top.clicked && !top.pressed);
    top.interactable = false;
    frame(press);
    CHECK(!top.pressed && !top.hovered && !top.focused);
    frame(release);
    CHECK(!top.clicked);
    frame({}, true, 43);
    CHECK(bottom.focused && !top.focused && !side.focused);
    frame({}, true, 40);
    CHECK(bottom.clicked && !top.clicked && !side.clicked);
    ui.input(ui.primary, {}, false);
    ui.input(ui.secondary, press);
    draw();
    CHECK(side.pressed && side.hovered && !bottom.clicked);
    ui.input(ui.secondary, release);
    draw();
    CHECK(side.clicked && !bottom.clicked && !top.clicked);
}
}

int main() {
    layout();
    retained();
    clipping();
    slider();
    interaction();
    Fixture headless(true);
    RectTransform rect;
    Image image;
    headless.registry.disconnect();
    headless.frame({{1, rect, image}});
    CHECK(headless.quads.empty());
}
