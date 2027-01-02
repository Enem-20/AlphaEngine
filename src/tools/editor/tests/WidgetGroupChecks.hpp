#pragma once
#include "WidgetSource.hpp"
#include "StyleDraft.hpp"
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

inline Status checkStyleAssets() {
    StyleDraft model;
    if (!model.load(StyleDraft::create("Custom"))) return fail("Style creation");
    auto colors = StyleDraft::defaults();
    colors["background"] = "#123456";
    auto sheet = model.update(true, "Night", colors, true);
    if (!sheet || !model.load(*sheet) || model.update(true, "Night", colors, true))
        return fail("Palette duplication");
    for (bool lua : {false, true}) {
        Authoring::CanvasPreview page;
        page.setPalettes({{"Custom_Night", UI::WidgetStyle{{}, 0, 0, 0x111111, 0x123456, 0, 0, 0}}});
        auto status = lua ? page.open(std::string_view(R"(ui:mount(Canvas{style="Custom_Night",scope="Children",Button{width=90,height=30}}))"), {}) :
                            page.openJson(R"({"type":"Canvas","style":"Custom_Night","scope":"Children","children":[{"type":"Button","width":90,"height":30}]})");
        if (!status) return status;
        GameFrame frame;
        if (auto s = page.draw(frame, Box{0,0,320,240}, [](auto) { return false; }); !s) return s;
        if (!frame.frame().count || frame.frame().commands[0].color != 0x123456) return fail("Project palette preview");
    }
    auto bad = model.update(false, "Body", {{"color", "#xyz"}});
    if (!bad || model.load(*bad) || !model.entries(true).contains("Night")) return fail("Style rollback");
    WidgetSource source;
    source.load(R"({"A":{"role":"Body"}})", false, true);
    auto linked = source.patchAsset("ui/styles/Custom.style.json");
    if (!linked) return fail(linked.error());
    source.load(*linked, false, true, *sheet);
    if (source.styleAsset() != "ui/styles/Custom.style.json" || source.inlineStyle() ||
        source.palettes().size() != 2 || source.value(0, "color") != "#eee7dfff")
        return fail("External style metadata");
    auto adjusted = source.patch(0, {{"style", "Night"}, {"scope", "Subtree"}});
    if (!adjusted || !adjusted->contains("Custom.style.json") || adjusted->contains("eee7df"))
        return fail("Style link was expanded during edit");
    auto detached = source.patchAsset("");
    if (!detached || detached->contains("$style") || !Alpha::Json::Codec{}.parse(*detached))
        return fail("Style reference removal");
    UI::WidgetLayout layout;
    auto doc = "{\"$style\":" + *sheet + R"(,"A":{"type":"Panel","style":"Night","scope":"Subtree"},
        "B":{"type":"Panel","parent":"A","style":"Slate","scope":"Children"},
        "C":{"type":"Panel","parent":"B"},"D":{"type":"Panel","parent":"C"},
        "E":{"type":"Panel","style":"Original","role":"Body","parent":"C"}})";
    if (!layout.load(doc) || layout["A"].color != 0x123456ff || layout["B"].color != 0x123456ff ||
        layout["C"].color != 0x20262eff || layout["D"].color != 0x123456ff || layout["E"].color != 0xeee7dfff)
        return fail("Palette scope and nearest override");
    if (!layout.load(R"({"A":{"style":"Pine","scope":"Descendants","color":"#112233ff"},
        "B":{"type":"Panel","parent":"A"},"C":{"type":"Panel","parent":"B"}})") ||
        layout["A"].color != 0x112233ff || layout["C"].color != 0x202825ff ||
        layout.load(R"({"A":{"scope":"Invalid"}})") || !layout.contains("C"))
        return fail("Descendant style or scope validation");
    return {};
}

inline Status checkWidgetStyles() {
    if (auto s = checkStyleAssets(); !s) return s;
    UI::WidgetLayout panels;
    constexpr auto authored = R"({"Button":{"color":"#aabbcc80","normal":"#556677ff","highlighted":"#ffeeddff"}})";
    if (!panels.load(authored) || panels["Button"].themedButton || panels["Button"].color != 0xaabbcc80 ||
        panels["Button"].normal != 0x556677ff || panels["Button"].highlighted != 0xffeeddff)
        return fail("Unstyled panel changed authored colors");
    WidgetSource source;
    constexpr auto sheet = R"({"$style":{"name":"Local","roles":{"Card":{"color":"#10111280"}}},
        "Panel":{"role":"Card"},"Action":{"role":"Card","color":"#223344ff"}})";
    source.load(sheet, false, true);
    if (!panels.load(sheet) || panels["Panel"].color != 0x10111280 || panels["Action"].color != 0x223344ff ||
        source.theme() != "Local" || source.size() != 2 || source.value(source.index("Panel"), "color") != "#10111280")
        return fail("Project style role or override");
    auto override = source.patch(source.index("Panel"), {{"style", "Local"}});
    if (!override || !panels.load(*override, "Pine") || panels["Panel"].color != 0x10111280 ||
        panels["Action"].color != 0x202825ff) return fail("Project style inside theme");
    source.load(R"({"$pixelScale":2,"A":{"color":"#11223380"},"B":{"style":"Original","color":"#332211ff"},"C":{"type":"Group","style":"Pine"},"Container":{}})", false, true);
    auto first = source.patchTheme("Slate");
    if (!first || !panels.load(*first) || panels["A"].color != 0x20262e80 || panels["B"].color != 0x332211ff ||
        panels["Container"].color != 0xffffffff || !panels["C"].group || panels["C"].group->borderColor >> 8 != 0x92b69e)
        return fail("Named panel theme or local override");
    source.load(*first, false, true);
    auto second = source.patchTheme("Walnut");
    if (!second || source.size() != 4 || source.theme() != "Slate" || !panels.load(*second) ||
        panels["A"].color != 0x29262480 || !panels.load(*second, "Plum") || panels["A"].color != 0x29242c80 ||
        panels.load(R"({"$theme":"Missing","A":{}})") || panels["A"].color != 0x29242c80)
        return fail("Theme replacement or validation");
    for (bool lua : {true, false}) {
        source.load(lua ? R"(ui:mount(Canvas{Button{x=10,y=12,width=90,height=30}}))" :
                          R"({"type":"Canvas","children":[{"type":"Button","x":10,"y":12,"width":90,"height":30}]})", lua, false);
        auto themed = source.patchTheme("Walnut");
        if (!themed) return fail(themed.error());
        {
            auto edited = source.patch(1, {{"tweenMs","500"}, {"tweenX","80"}, {"tweenEase","1"},
                                            {"id","confirm"}, {"readFrom","model#label.Label.text"}});
            if (!edited) return fail(edited.error());
            WidgetSource updated;
            updated.load(*edited, lua, false);
            if (updated.value(1, "id") != "confirm" || updated.value(1, "readFrom") != "model#label.Label.text" ||
                updated.patch(1, {{"readFrom", "invalid"}}) || updated.patch(1, {{"tweenLoop", "3"}}) ||
                updated.patch(1, {{"tweenMs", "-1"}})) return fail("Invalid widget binding or tween");
            auto unbound = updated.patch(1, {{"readFrom", ""}});
            if (!unbound || unbound->contains("readFrom")) return fail("Widget binding not removed");
            Authoring::CanvasPreview page;
            if (auto s = lua ? page.open(*unbound, {}) : page.openJson(*unbound); !s) return s;
            const Box view{0,0,320,240};
            if (auto s = page.test(view, {}, .25f); !s) return s;
            if (!page.hit(52, 15, 0, true) || page.hit(12, 15, 0, true)) return fail("Tween preview midpoint");
            if (auto s = page.test(view, {}, .25f); !s) return s;
            if (!page.hit(12, 15, 0, true)) return fail("Tween preview endpoint");
        }
        source.load(*themed, lua, false);
        for (auto style : {"Pine", "Inherit", "Original"}) {
            auto local = source.patch(1, {{"style",style}});
            if (!local) return fail(local.error());
            Authoring::CanvasPreview page;
            if (auto status = lua ? page.open(*local, {}) : page.openJson(*local); !status) return status;
            GameFrame frame;
            if (auto status = page.draw(frame, Box{0,0,320,240}, [](auto) { return false; }); !status) return status;
            const unsigned expected = style == std::string_view("Inherit") ? 0x945d42 :
                                      style == std::string_view("Original") ? UI::Button{}.highlight >> 8 : 0x507362;
            if (!frame.frame().count || frame.frame().commands[0].color != expected)
                return fail(lua ? "Lua button style" : "JSON button style");
        }
    }
    Authoring::CanvasPreview invalid;
    if (invalid.open(std::string_view(R"(ui:mount(Canvas{theme="Missing",style="Original"}))"), {}))
        return fail("Unknown Lua theme accepted");
    return {};
}

inline Status checkWidgetGroups() {
    if (auto status = checkWidgetStyles(); !status) return status;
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
