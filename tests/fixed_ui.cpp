#include "Check.hpp"
#include <Alpha/Engine/FixedUI.hpp>

using namespace Alpha::Engine;
using namespace Alpha::Engine::UI;

static void checkCaption() {
    FixedScene<1, RectTransform, FixedText> page;
    FixedUI<1> ui;
    auto* row = page.createObject();
    auto* area = row->addComponent(RectTransform{.width=7, .height=5});
    auto* text = row->addComponent(FixedText{"HH", 5});
    auto check = [&](unsigned first, unsigned last, bool stacked) {
        unsigned pixels[2]{};
        auto plot = [&](int x, int y, int w, int h, unsigned) {
            CHECK(x >= 0 && y >= 0 && w > 0 && h > 0 && x + w <= 7 && y + h <= 11);
            for (int j = y; j < y + h; ++j)
                for (int i = x; i < x + w; ++i) {
                    const int local = i - int(area->x);
                    const int column = local % 4, line = j % 6;
                    CHECK(local >= 0 && column < 3 && line < 5);
                    const int index = stacked ? j / 6 : local / 4;
                    CHECK(index < 2);
                    pixels[index] |= 0x4000u >> (3 * line + column);
                }
            return true;
        };
        MUST(ui.frame(page, 7, 11, {}, plot));
        CHECK(pixels[0] == first && pixels[1] == last);
    };
    auto h = fixed::glyph('H');
    check(h, h, false);
    area->x = -1;
    check(h & 0b011'011'011'011'011, h, false);
    area->x = 0;
    *text = FixedText{"HЯ", 5};
    check(h, fixed::glyph(0x42f), false);
    area->width = 3;
    area->height = 11;
    *text = FixedText{"H A", 5};
    text->wrapText = true;
    check(h, fixed::glyph('A'), true);
    *text = FixedText{"H\nA", 5};
    check(h, fixed::glyph('A'), true);
}

template<unsigned Capacity>
static void checkContentOrder() {
    FixedPage<2> page;
    FixedUI<Capacity> ui;
    auto* a = page.createObject();
    auto* b = page.createObject();
    CHECK(a && b);
    CHECK(a->addComponent(RectTransform{.width=10, .height=10, .order=1}));
    CHECK(b->addComponent(RectTransform{.width=10, .height=10}));
    CHECK(a->addComponent(FixedImage{.color=0xff0000ff}));
    CHECK(b->addComponent(FixedImage{.color=0x00ff00ff}));
    auto check = [&](unsigned first, unsigned second) {
        unsigned count = 0;
        auto paint = [&](int, int, int, int, unsigned color) {
            CHECK(color == (count++ ? second : first));
            return true;
        };
        MUST(ui.frame(page, 20, 20, {}, paint));
        CHECK(count == (second ? 2u : 1u));
    };
    check(0x00ff00, 0xff0000);
    CHECK(b->removeComponent<FixedImage>());
    check(0xff0000, 0);
    CHECK(b->addComponent(FixedImage{.color=0x0000ffff}));
    check(0x0000ff, 0xff0000);
    a->getComponent<RectTransform>()->order = -1;
    check(0xff0000, 0x0000ff);
}

static void checkIndexedFocus() {
    FixedPage<3> page;
    FixedUI<0> ui;
    auto button = [&] {
        auto* item = page.createObject();
        CHECK(item && item->addComponent<RectTransform>() && item->addComponent<Button>());
        return item;
    };
    auto* first = button();
    auto* second = button();
    auto* third = button();
    auto frame = [&](Navigation keys = {}) {
        return ui.frame(page, 320, 240, keys, [](auto...) { return true; });
    };
    MUST(frame());
    MUST(frame({.down=true}));
    MUST(frame({.activate=true, .held=true}));
    auto* control = second->getComponent<Button>();
    CHECK(control->focused && control->clicked && control->pressed);
    MUST(frame());
    CHECK(control->focused && !control->clicked && !control->pressed);
    first->getComponent<RectTransform>()->visible = false;
    MUST(frame());
    CHECK(control->focused);
    second->getComponent<RectTransform>()->visible = false;
    MUST(frame());
    MUST(frame({.activate=true}));
    CHECK(!control->focused && !control->clicked && third->getComponent<Button>()->clicked);
    second->getComponent<RectTransform>()->visible = true;
    MUST(frame({.up=true}));
    CHECK(control->focused);
    control->interactable = false;
    MUST(frame());
    CHECK(ui.focus() == third->id() && !control->focused);
    CHECK(second->addComponent<Slider>());
    CHECK_ERROR(frame());
    CHECK(second->removeComponent<Button>());
    second->getComponent<Slider>()->step = -1;
    CHECK_ERROR(frame());
    second->getComponent<Slider>()->step = .25f;
    MUST(frame({.up=true}));
    MUST(frame({.right=true}));
    CHECK(second->getComponent<Slider>()->value == .25f);
    CHECK(page.destroyObject(*second));
    MUST(frame());
    CHECK(ui.focus() == third->id());
    CHECK(page.destroyObject(*third));
    auto* replacement = button();
    MUST(frame({.activate=true}));
    CHECK(ui.focus() == replacement->id() && replacement->getComponent<Button>()->clicked);
    replacement->setActive(false);
    MUST(frame());
    CHECK(ui.focus() == 0);
}

template<unsigned Capacity>
static void checkAdaptiveLayout() {
    FixedPage<4> page;
    FixedUI<Capacity> ui;
    auto* first = page.createObject();
    auto* root = page.createObject();
    auto* second = page.createObject();
    auto* last = page.createObject();
    CHECK(root->addComponent(RectTransform{.width=0, .height=0}));
    auto* grid = root->addComponent(Grid{.padding=4, .gap=3, .minCellWidth=30, .columns=2});
    CHECK(grid);
    unsigned tag = 0;
    for (auto* item : {first, second, last}) {
        CHECK(item->addComponent(RectTransform{.parent=root->id(), .width=42, .height=12}));
        CHECK(item->addComponent(FixedImage{.color=(++tag << 8) | 255}));
    }
    Pixels cells[4]{};
    auto draw = [&](int width) {
        return ui.frame(page, width, 160, {}, [&](int x, int y, int w, int h, unsigned color) {
            CHECK(color && color <= 3);
            cells[color] = {x, y, w, h};
            return true;
        });
    };
    MUST(draw(111));
    CHECK(cells[1].width == 50 && cells[2].x == 57 && cells[3].y == 19);
    grid->columns = 0;
    MUST(draw(111));
    CHECK(cells[1].width == 33 && cells[3].x == 75 && cells[3].y == 4);
    grid->minCellWidth = 0;
    CHECK_ERROR(draw(111));
    grid->minCellWidth = 30;
    CHECK(root->addComponent<Row>());
    CHECK_ERROR(draw(111));
    CHECK(root->removeComponent<Grid>());
    second->getComponent<RectTransform>()->visible = false;
    MUST(draw(111));
    CHECK(cells[1].width == 53 && cells[3].width == 52 && cells[3].x == 59);
    CHECK(root->removeComponent<Row>());
    CHECK(root->addComponent(Flow{.gap=3}));
    MUST(draw(87));
    CHECK(cells[3].x == 45 && cells[3].y == 0);
    MUST(draw(86));
    CHECK(cells[3].x == 0 && cells[3].y == 15);
    MUST(draw(20));
    CHECK(cells[1].width == 20 && cells[3].width == 20);
}

template<unsigned Capacity>
static void checkNestedLayout() {
    FixedPage<4> page;
    FixedUI<Capacity> ui;
    auto* first = page.createObject();
    auto* row = page.createObject();
    auto* root = page.createObject();
    auto* last = page.createObject();
    CHECK(root->addComponent(Canvas{.referenceWidth=100, .referenceHeight=60}));
    CHECK(root->addComponent(Grid{.padding=2, .columns=1}));
    auto* bounds = row->addComponent(RectTransform{.parent=root->id(), .height=20});
    CHECK(bounds && row->addComponent(Row{.padding=1, .gap=2}));
    for (auto* child : {first, last}) {
        CHECK(child->addComponent(RectTransform{.parent=row->id(), .height=30}));
        CHECK(child->addComponent(FixedImage{}));
    }
    unsigned count{};
    auto draw = [&](int scale) {
        count = 0;
        MUST(ui.frame(page, 100 * scale, 60 * scale, {}, [&](int x, int y, int w, int h, unsigned) {
            CHECK(x == (count ? 51 : 3) * scale && y == 3 * scale);
            CHECK(w == 46 * scale && h == 18 * scale);
            ++count;
            return true;
        }));
        return count;
    };
    CHECK(draw(2) == 2);
    bounds->visible = false;
    CHECK(draw(2) == 0);
    bounds->visible = true;
    bounds->parent = 1000;
    CHECK(draw(1) == 0);
    bounds->parent = root->id();
    CHECK(draw(1) == 2);
}

template<unsigned Capacity>
static void checkGroupLayout() {
    FixedPage<3> page;
    FixedUI<Capacity> ui;
    auto* line = page.createObject();
    auto* group = page.createObject();
    auto* nested = page.createObject();
    CHECK(line && group && nested);
    CHECK(group->addComponent(RectTransform{.width=90, .height=60}));
    auto* style = group->addComponent(Group{.title="Test", .padding=3, .headerHeight=12});
    CHECK(style && nested->addComponent(RectTransform{.parent=group->id(), .width=0, .height=0, .relativeWidth=1, .relativeHeight=1}));
    CHECK(nested->addComponent(Group{.padding=2, .borderWidth=0, .background=0}));
    CHECK(line->addComponent(RectTransform{.parent=nested->id(), .x=-10, .width=150, .height=6}));
    CHECK(line->addComponent(Separator{.color=0xff00ffff}));
    Pixels drawn{};
    auto frame = [&] {
        drawn = {};
        MUST(ui.frame(page, 320, 240, {}, [&](int x, int y, int w, int h, unsigned rgb) {
            if (rgb == 0xff00ff) drawn = {x, y, w, h};
            return true;
        }));
    };
    frame();
    CHECK(drawn.x == 6 && drawn.y == 20 && drawn.width == 78 && drawn.height == 1);
    style->padding = 5;
    frame();
    CHECK(drawn.x == 8 && drawn.width == 74);
    style->headerHeight = 1000;
    frame();
    CHECK(drawn.empty());
    CHECK(group->removeComponent<Group>());
    frame();
    CHECK(drawn.x == 2 && drawn.y == 4 && drawn.width == 86);
}

int main() {
    checkNestedLayout<4>();
    checkAdaptiveLayout<4>();
    checkGroupLayout<3>();
#if !ALPHA_PS1
    checkNestedLayout<0>();
    checkAdaptiveLayout<0>();
    checkGroupLayout<0>();
#endif
    checkContentOrder<0>();
    checkContentOrder<2>();
    checkIndexedFocus();
    checkCaption();
    FixedPage<5> page;
    FixedUI<5> ui;
    auto* first = page.createObject();
    auto* second = page.createObject();
    auto* root = page.createObject();
    auto* meter = page.createObject();
    auto* last = page.createObject();
    CHECK(first && second && root && meter && last);
    auto* canvas = root->addComponent(Canvas{.referenceWidth = 160, .referenceHeight = 120});
    auto* box = root->addComponent(RectTransform{.x=12, .y=4, .width=100, .height=80, .clipChildren=true});
    CHECK(canvas && box);
    CHECK(root->addComponent(FixedImage{.color=0x010203ff}));
    CHECK(first->addComponent(RectTransform{.parent=root->id(), .x=-4, .width=12, .height=10}));
    auto* button = first->addComponent<Button>();
    CHECK(button && first->addComponent(FixedText{"OK", 5}));
    CHECK(second->addComponent(RectTransform{.parent=root->id(), .y=16, .height=12}));
    auto* slider = second->addComponent(Slider{.value=.75f, .step=.25f});
    CHECK(slider);
    auto* progress = meter->addComponent(ProgressBar{.value=.25f});
    CHECK(progress && meter->addComponent(RectTransform{.parent=root->id(), .anchorY=1, .pivotY=1,
                                                      .width=0, .height=2, .relativeWidth=1, .order=1}));
    CHECK(last->addComponent(RectTransform{.parent=root->id(), .y=48, .height=10}));
    CHECK(last->addComponent(Button{.interactable=false}));

    struct Draw {
        Pixels pixels;
        unsigned color;
    };
    Draw draws[64]{};
    unsigned used = 0;
    auto fill = [&](int x, int y, int w, int h, unsigned color) {
        CHECK(used < 64 && x >= 24 && y >= 8 && w > 0 && h > 0 && x + w <= 224 && y + h <= 168);
        draws[used++] = {{x, y, w, h}, color};
        return true;
    };
    auto frame = [&](Navigation keys = {}) {
        used = 0;
        return ui.frame(page, 320, 240, keys, fill);
    };
    MUST(frame());
    CHECK(button->focused && !button->clicked && ui.focus() == first->id());
    CHECK(used > 8 && used < 25);
    CHECK(draws[0].color == 0x010203 && draws[0].pixels.width == 200);
    CHECK(draws[1].color == button->highlight >> 8 && draws[1].pixels.width == 16);
    CHECK(draws[used - 1].color == progress->fill >> 8 && draws[used - 1].pixels.width == 50);
    CHECK(draws[used - 1].pixels.y == 164 && draws[used - 1].pixels.height == 4);
    MUST(frame({.activate=true, .held=true}));
    CHECK(button->clicked && button->pressed && draws[1].color == button->active >> 8);
    MUST(frame({.held=true}));
    CHECK(!button->clicked && button->pressed);
    MUST(frame({.down=true, .right=true}));
    CHECK(!button->pressed && !button->focused && ui.focus() == second->id() && slider->value == 1);
    MUST(frame({.right=true}));
    CHECK(slider->value == 1);
    MUST(frame({.left=true}));
    CHECK(slider->value == .75f);
    MUST(frame({.down=true}));
    CHECK(ui.focus() == first->id());
    MUST(frame({.up=true}));
    CHECK(ui.focus() == second->id());
    slider->interactable = false;
    MUST(frame());
    CHECK(button->focused);
    canvas->visible = false;
    MUST(frame({.activate=true}));
    CHECK(!used && !button->focused && !button->clicked && !ui.focus());
    canvas->visible = true;
    CHECK_ERROR(ui.frame(page, 320, 240, {}, [](auto...) { return false; }));
    CHECK_ERROR(FixedUI<4>{}.frame(page, 320, 240, {}, fill));
    CHECK_ERROR(ui.frame(page, 0, 240, {}, fill));
    slider->step = -1;
    CHECK_ERROR(frame());
    slider->step = .5f;
    progress->value = std::numeric_limits<float>::quiet_NaN();
    CHECK_ERROR(frame());
    progress->value = .5f;
    CHECK(second->addComponent<Button>());
    CHECK_ERROR(frame());
    CHECK(second->removeComponent<Button>());
    CHECK(root->removeComponent<Canvas>());
    box->parent = first->id();
    CHECK_ERROR(frame());
    box->parent = 0;
    auto* image = root->getComponent<FixedImage>();
    *image = FixedImage{"icon", 0x111111ff};
    CHECK_ERROR(frame());
    bool textured = false;
    auto texture = [&](const char* name, Pixels area, Pixels crop, unsigned rgb) {
        CHECK(std::string(name) == "icon" && rgb == 0x111111 && area.x == 12 && crop.width == 100);
        textured = true;
        return true;
    };
    MUST(ui.frame(page, 320, 240, {}, [](auto...) { return true; }, texture));
    CHECK(textured);

    FixedScene<1, RectTransform, FixedText> subset;
    auto* row = subset.createObject();
    CHECK(row && row->addComponent(RectTransform{.width=3, .height=5}));
    CHECK(row->addComponent(FixedText{"H", 5}));
    unsigned bits = 0;
    auto plot = [&](int x, int y, int w, int h, unsigned) {
        for (int j = y; j < y + h; ++j)
            for (int i = x; i < x + w; ++i)
                bits |= 0x4000u >> (3 * j + i);
        return true;
    };
    MUST(ui.frame(subset, 320, 240, {}, plot));
    CHECK(bits == 0b101'101'111'101'101);
}
