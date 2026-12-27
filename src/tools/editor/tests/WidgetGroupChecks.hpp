#pragma once
#include "WidgetSource.hpp"
#include <Alpha/Engine/Authoring/CanvasPreview.hpp>
#include <Alpha/Engine/WidgetLayout.hpp>

namespace Editor {
inline Status checkAdaptiveLayouts() {
    using Page = Authoring::CanvasPreview;
    const Box wide{0, 0, 210, 120}, small{0, 0, 120, 120};
    Page page;
    const std::string code = R"(
        local spacing=ui:state(10)
        ui:mount(Grid{minCellWidth=70, gap=ui:bind(spacing,function() return spacing:get() end),
            Button{height=20,text="A",onClick=function() spacing:set(4) end},
            Button{height=30,text="B"}, Button{height=20,text="C"}})
    )";
    if (auto status = page.open(code, {}); !status) return status;
    if (auto status = page.prepare(wide); !status) return status;
    auto hit = [&](int x, int y, std::string_view name) {
        auto* child = page.hit(x, y, 0, true);
        return child && child->text == name;
    };
    if (!hit(110, 0, "B") || !hit(0, 40, "C") || page.hit(105, 1, 0, true)) return fail("Grid wrapping");
    if (auto status = page.prepare(small); !status) return status;
    if (!hit(0, 30, "B") || !hit(0, 70, "C")) return fail("Grid resize");
    if (auto status = page.test(small, {5, 5, true, true, false}, .016f); !status) return status;
    if (auto status = page.test(small, {5, 5, false, false, true}, .016f); !status) return status;
    if (!hit(0, 24, "B")) return fail("Grid binding cache");
    Page nested;
    auto source = R"({"type":"Row","gap":10,"children":[
        {"type":"Flow","gap":5,"children":[{"type":"Button","width":45,"height":15},
        {"type":"Button","width":50,"height":20}]},{"type":"Button"}]})";
    if (auto status = nested.openJson(source); !status) return status;
    if (auto status = nested.prepare(wide); !status) return status;
    if (!nested.hit(50, 2, 0, true) || nested.hit(48, 2, 0, true)) return fail("Flow exact fit");
    if (auto status = nested.prepare(small); !status) return status;
    if (!nested.hit(0, 20, 0, true) || nested.hit(50, 2, 0, true)) return fail("Nested Flow resize");
    UI::WidgetLayout named;
    if (!named.load(R"({"Root":{"type":"Grid","gap":10,"minCellWidth":70},
        "a":{"parent":"Root","anchorMax":[0,0],"sizeDelta":[80,20]},
        "b":{"parent":"Root","anchorMax":[0,0],"sizeDelta":[80,20]}})")) return fail("Named grid load");
    auto b = named.place("b", {0,0,120,120}, 1);
    if (b.x != 0 || b.y != 30 || b.w != 120) return fail("Named grid placement");
    for (auto kind : {"Row", "Grid", "Flow"}) {
        WidgetSource tree;
        tree.load("ui:mount(Canvas{})", true, false);
        auto container = tree.add(0, kind);
        if (!container) return fail(container.error());
        tree.load(*container, true, false);
        auto child = tree.add(1, "Button");
        if (!child) return fail(child.error());
        tree.load(*child, true, false);
        Page edited;
        if (auto status = edited.open(*child, {}); !status) return status;
        if (auto status = edited.prepare(small); !status) return status;
        if (!tree.matches(edited) || !tree.managed(2) || !edited.hit(1,1,0,true)) return fail("Layout editor creation");
    }
    return {};
}

inline Status checkWidgetGroups() {
    using Page = Authoring::CanvasPreview;
    const Box view{0, 0, 320, 240};
    const std::string lua = R"(
        local pad=ui:state(5)
        ui:mount(Canvas{
            Group{title="Options",x=10,y=20,width=120,height=90,headerHeight=20,
                  padding=ui:bind(pad,function() return pad:get() end),
                  Button{width=200,height=20,onClick=function() pad:set(12) end},
                  Separator{y=25,width=92,height=8,thickness=2,inset=4}}
        })
    )";
    Page page;
    if (auto status = page.open(lua, {}); !status) return status;
    if (auto status = page.prepare(view); !status) return status;
    auto button = [&] (int x, int y) { return page.hit(x, y, 0, true); };
    if (!button(16, 46) || button(15, 46) || button(16, 45) || button(124, 46) ||
        !page.hit(17, 22) || page.hit(17, 22)->text != "Options")
        return fail("Group content, clipping or header picking");
    if (auto status = page.test(view, {17, 47, true, true, false}, .016f); !status) return status;
    if (auto status = page.test(view, {17, 47, false, false, true}, .016f); !status) return status;
    if (!page.clicked() || button(17, 47) || !button(23, 53)) return fail("Stale bound group padding");
    WidgetSource generated;
    generated.load(R"(ui:mount(Canvas{Group{["title"]="Options",Separator{["vertical"]=true}}}))", true, false);
    if (generated.size() != 3 || generated.value(1, "title") != "Options" || !generated.patch(2, {{"vertical", "false"}}))
        return fail("Generated Lua group properties");
    Page cropped;
    const std::string clipped = "ui:mount(Canvas{Group{width=50,height=50,Label{y=100,text='Below'}}})";
    generated.load(clipped, true, false);
    if (auto status = cropped.open(clipped, {}); !status) return status;
    if (auto status = cropped.prepare(view); !status) return status;
    if (!generated.matches(cropped) || cropped.hit(10, 114)) return fail("Clipped children must remain editable");
    const auto line = UI::decoration::line({10, 20, 12, 50}, {.vertical=true, .thickness=2, .inset=3}, 2);
    if (line.x != 14 || line.y != 26 || line.width != 4 || line.height != 38)
        return fail("Scaled vertical separator");
    UI::GameCanvas canvas;
    auto* parent = canvas.createObject();
    if (!parent || !parent->addComponent(UI::RectTransform{.width=100, .height=60}))
        return fail("Group root");
    auto* group = parent->addComponent(UI::Group{.title="A", .padding=4, .headerHeight=16});
    auto* child = canvas.createObject();
    if (!group || !child || !child->addComponent(UI::RectTransform{.parent=parent->id(), .width=0, .height=8, .relativeWidth=1}) ||
        !child->addComponent(UI::Separator{.thickness=2, .inset=3, .color=0x123456ff}))
        return fail("Separator child");
    UI::Pixels result{};
    auto paint = [&](int x, int y, int w, int h, unsigned color) {
        if (color == 0x123456) result = {x, y, w, h};
        return true;
    };
    if (auto status = canvas.frame(320, 240, {}, paint); !status) return status;
    if (result.x != 8 || result.y != 24 || result.width != 84 || result.height != 2)
        return fail("Horizontal separator in group");
    group->title[0] = 0;
    if (auto status = canvas.frame(320, 240, {}, paint); !status) return status;
    if (result.y != 8) return fail("Empty title left header space");
    for (bool script : {false, true}) {
        WidgetSource tree;
        tree.load(script ? "ui:mount(Canvas{})" : R"({"type":"Canvas"})", script, false);
        auto root = tree.add(0, "Group");
        if (!root) return fail(root.error());
        tree.load(*root, script, false);
        auto content = tree.add(1, "Separator");
        if (!content) return fail(content.error());
        tree.load(*content, script, false);
        auto edited = tree.patch(2, {{"vertical", "true"}, {"color", "#88bbccff"}});
        if (!edited) return fail(edited.error());
        Page preview;
        if (auto status = script ? preview.open(*edited, {}) : preview.openJson(*edited); !status) return status;
        if (auto status = preview.prepare(view); !status) return status;
        if (preview.items().size() != 3 || !tree.matches(preview)) return fail("Editor group insertion");
    }
    WidgetSource named;
    named.load(R"({"Root":{}})", false, true);
    auto root = named.add(0, "Group");
    if (!root) return fail(root.error());
    named.load(*root, false, true);
    auto content = named.add(1, "Separator");
    if (!content) return fail(content.error());
    named.load(*content, false, true);
    auto vertical = named.patch(2, {{"vertical", "true"}});
    UI::WidgetLayout layout;
    if (!vertical || !layout.load(*vertical) || !layout["Separator"].separator->vertical) return fail("Named group creation");
    auto box = layout.place("Separator", {0,0,320,240}, 1);
    if (box.x != 70 || box.y != 126 || box.w != 180 || box.h != 10) return fail("Named group offset");
    return checkAdaptiveLayouts();
}
}
