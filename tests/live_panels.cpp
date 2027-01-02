#include "Check.hpp"
#include <Alpha/Engine/PanelCanvas.hpp>
#include <Alpha/Engine/PanelLayout.hpp>
#include <Alpha/Engine/PanelWidgets.hpp>

using namespace Alpha::Engine::UI;

static constexpr auto original = R"({"$liveSource":"ui/A.ui.json",
    "panel":{"color":"#002244ff"},"item":{"parent":"panel","normal":"#aaaaaa00","highlighted":"#0000ff00"}})";
static constexpr auto edit = R"({"panel":{"color":"#224466ff","position":[2,4]},
    "item":{"parent":"panel","normal":"#dddddd00","highlighted":"#1122ff00","disabled":"#44444444"}})";

static void refresh() {
    LivePanels panels;
    LivePanels::Scope scope(panels);
    GameCanvas canvas;
    WidgetLayout input;
    CHECK(input.load(original));
    PanelWidgets ui;
    CHECK(ui.mount(canvas, "A", [&](PanelWidgets& mount) {
        if (!mount.add("panel", Group{.background=input["panel"].color}) || !mount.add("label", Label{})) return false;
        auto& item = input.buttonSpec("item");
        if (!mount.add("item2", Button{.normal=item.normal, .highlight=item.highlighted, .disabled=item.disabled})) return false;
        auto& other = input.buttonSpec("item", true);
        return mount.add("item3", Button{.normal=other.normal|255, .highlight=other.highlighted|255});
    }));
    auto layout = std::move(input);
    const auto& panel = layout["panel"];
    auto* button = ui.button("item2");
    auto* label = ui.find("label")->getComponent<Label>();
    CHECK(button && label);
    button->highlight = 123;
    button->pressed = true;
    button->interactable = false;
    ui.caption("label", "text", 45, 12);
    label->color = 67;
    CHECK(MUST(panels.reload("assets/ui/A.ui.json", edit)) == 1);
    CHECK(button == ui.button("item2") && !button->interactable && button->pressed);
    CHECK(button->highlight == 123 && button->normal == 0xdddddd00 && button->disabled == 0x44444444);
    CHECK(ui.button("item3")->normal == 0xddddddff && ui.button("item3")->highlight == 0x1122ffff);
    CHECK(ui.find("panel")->getComponent<Group>()->background == 0x224466ff);
    CHECK(&panel == &layout["panel"] && panel.color == 0x224466ff);
    CHECK(layout.place("panel", {0,0,30,40}, 1).x == 2);
    auto caption = ui.caption("label", "text", 22, 16);
    CHECK(caption.color == 67 && caption.size == 16);
    CHECK_ERROR(panels.reload("ui/A.ui.json", R"({"panel":{},"item":{}})"));
    CHECK(layout["panel"].position[0] == 2);
    CHECK_ERROR(panels.reload("ui/A.ui.json", R"({"panel":{"color":"bad"}})"));
    CHECK(layout["panel"].color == 0x224466ff);
    WidgetLayout remount;
    CHECK(remount.load(original) && remount["panel"].color == 0x224466ff);
    CHECK(MUST(panels.reload("ui/A.ui.json", edit)) == 2);
    CHECK(MUST(panels.reload("ui/Other.ui.json", edit)) == 0);
}

static void transaction() {
    LivePanels one, two;
    LivePanels::Scope scope(one);
    WidgetLayout a, b, other;
    CHECK(a.load(original));
    CHECK(b.load(R"({"$liveSource":"ui/B.ui.json","panel":{"color":"#abcdef00"}})"));
    {
        LivePanels::Scope isolated(two);
        CHECK(other.load(original));
    }
    LivePanels::Source batch[]{{"ui/A.ui.json", edit}, {"assets/ui/B.ui.json", R"({"other":{}})"}};
    CHECK_ERROR(one.reload(batch));
    CHECK(a["panel"].color == 0x002244ff);
    CHECK(b["panel"].color == 0xabcdef00);
    batch[1].second = R"({"panel":{"color":"#fe123400"}})";
    CHECK(MUST(one.reload(batch)) == 2);
    CHECK(a["panel"].color == 0x224466ff && b["panel"].color == 0xfe123400);
    CHECK(other["panel"].color == 0x002244ff);
    a = {};
    CHECK(MUST(one.reload("ui/A.ui.json", edit)) == 0);
}

static void inactive() {
    constexpr auto embedded = R"({"$liveSource":"ui/B.ui.json","panel":{"color":"#abcdef00"}})";
    LivePanels panels;
    LivePanels::Scope scope(panels);
    WidgetLayout a, b;
    CHECK(a.load(original));
    LivePanels::Source batch[]{{"ui/A.ui.json", edit}, {"assets/ui/B.ui.json", R"({"panel":{"color":"bad"}})"}};
    CHECK_ERROR(panels.reload(batch));
    CHECK(a["panel"].color == 0x002244ff);
    batch[1].second = R"({"panel":{"color":"#fe123400"}})";
    CHECK(MUST(panels.reload(batch)) == 1);
    CHECK(a["panel"].color == 0x224466ff);
    CHECK(b.load(embedded) && b["panel"].color == 0xfe123400);
    b = {};
    CHECK(MUST(panels.reload("ui/B.ui.json", R"({"other":{}})")) == 0);
    CHECK(b.load(embedded) && b["panel"].color == 0xfe123400);
    b = {};
    CHECK(MUST(panels.reload("ui/B.ui.json", R"({"panel":{"color":"#88776655"}})")) == 0);
    CHECK(b.load(embedded) && b["panel"].color == 0x88776655);
    CHECK(MUST(panels.reload("ui/C.ui.json", R"({"other":{}})")) == 0);
    WidgetLayout c;
    CHECK(c.load(R"({"$liveSource":"ui/C.ui.json","panel":{"color":"#abcdef00"}})"));
    CHECK(c["panel"].color == 0xabcdef00);
}

static void glyphs() {
    constexpr auto font = R"(info size=10
common lineHeight=10 scaleW=64 scaleH=32 pages=1
page id=0 file="sheet.png"
chars count=3
char id=65 x=8 y=4 width=8 height=8 xoffset=0 yoffset=0 xadvance=8 page=0
char id=66 x=16 y=4 width=8 height=8 xoffset=0 yoffset=0 xadvance=8 page=0
char id=63 x=24 y=4 width=8 height=8 xoffset=0 yoffset=0 xadvance=8 page=0
kernings count=1
kerning first=65 second=66 amount=-2
)";
    Alpha::Engine::GameFrame retained;
    {
        PanelCanvas panel;
        Alpha::Engine::GameFrame frame;
        CHECK(panel.load("ui/font.fnt", font, {}));
        CHECK(panel.begin(frame, {0, 0, 80, 40}));
        panel.label({0, 0, 80, 20}, "AAB?Z", 10, 0xffffff);
        auto first = frame.frame();
        CHECK(panel.ok() && first.count == 5 && !first.styles);
        auto* ink = first.commands[0].surface.material;
        CHECK(ink && ink->offsetU == .125f && ink->scaleU == .125f);
        CHECK(first.commands[1].surface.material == ink);
        CHECK(first.commands[2].surface.material->offsetU == .25f);
        CHECK(first.commands[3].surface.material == first.commands[4].surface.material);
        MUST(retained.append(first));

        frame.begin();
        CHECK(panel.begin(frame, {0, 0, 80, 40}));
        panel.label({0, 0, 80, 40}, "A", 20, 0x123456);
        CHECK(frame.frame().count == 1 && frame.frame().commands[0].surface.material == ink);
        CHECK(frame.frame().commands[0].color == 0x123456);
        panel.label({-4, 0, 80, 20}, "A", 10, 0xffffff);
        CHECK(frame.frame().count == 2);
        auto* crop = frame.frame().commands[1].surface.material;
        CHECK(crop != ink && crop->offsetU == .1875f && crop->scaleU == .0625f);

        frame.begin();
        // The B wraps. Kerning from the rejected pair must not shift the
        // right-aligned first line. Nor should an explicit newline add width.
        panel.label({0, 0, 10, 40}, "AB", 10, 0xffffff, 4);
        CHECK(frame.frame().count == 2 && frame.frame().commands[0].points[0].x == 2);
        frame.begin();
        panel.label({0, 0, 30, 40}, "AB\nA", 10, 0xffffff, 4);
        CHECK(frame.frame().count == 3 && frame.frame().commands[0].points[0].x == 16 &&
              frame.frame().commands[2].points[0].x == 22);

        frame.begin();
        CHECK(panel.load("other/font.fnt", font, {}));
        CHECK(panel.begin(frame, {0, 0, 80, 40}));
        panel.label({0, 0, 12, 12}, "AA", 10, 0xffffff);
        CHECK(frame.frame().count == 2 && frame.frame().commands[0].surface.material->texture == "other/sheet.png");
    }
    auto* ink = retained.frame().commands[0].surface.material;
    CHECK(ink->texture == "ui/sheet.png" && ink->offsetU == .125f && ink->scaleU == .125f);
}

int main() {
    glyphs();
    refresh();
    transaction();
    inactive();
}
