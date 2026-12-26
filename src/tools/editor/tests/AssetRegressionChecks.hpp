#pragma once
#include "Workspace.hpp"

namespace Editor {
inline Status checkOriginLinks() {
    Scene base{"Origin", {}};
    base.append({"Root", "Rectangle", 50, 50, 10, 10, "#ffffff"});
    base.append({"Child", "Rectangle", 60, 60, 10, 10, "#ffffff"}, 0);
    base.append({"Other", "Rectangle", 70, 60, 10, 10, "#ffffff"}, 0);
    base.objects[1].components.push_back({"Preview", {{"left", 1}, {"right", 2}}});
    auto local = base;
    const std::string name = "Fixture.origin.json";
    local.objects[0].origin = name;
    if (auto s = OriginMerge::identify(local, 0, base); !s) return s;
    auto apply = [&](const Scene& old, const Scene& source) -> Status {
        auto next = local;
        OriginMerge merge(old, source);
        if (auto s = merge.prepare(); !s) return s;
        if (auto s = merge.apply(next, local, name, 0); !s) return s;
        local = std::move(next);
        return {};
    };
    int clone = local.duplicate(1);
    if (clone < 0 || local.objects[clone].originNode) return fail("Duplicated Origin child still linked");
    auto changed = base;
    changed.objects[1].color = local.objects[1].color = "#123456";
    changed.objects[1].components.back().fields[0].value = local.objects[1].components.back().fields[0].value = 8;
    if (auto s = apply(base, changed); !s) return s;
    auto bytes = serialize(local, "json");
    if (!bytes) return fail(bytes.error());
    auto loaded = deserialize<Scene>(*bytes, "json");
    if (!loaded) return fail(loaded.error());
    local = std::move(*loaded);
    auto reordered = changed;
    reordered.objects[1].color = "#aabbcc";
    reordered.objects[1].components.back().fields[0].value = 9;
    reordered.objects[1].components.back().fields[1].value = 4;
    std::swap(reordered.objects[1], reordered.objects[2]);
    if (auto s = apply(changed, reordered); !s) return s;
    if (local.objects[1].name != "Other" || local.objects[2].name != "Child" ||
        local.objects[2].originNode != base.objects[1].id || local.objects[clone].color != "#ffffff")
        return fail("Origin order or detached child changed");
    if (local.objects[2].color != "#123456") return fail("Coincident override lost after reload");
    auto& fields = local.objects[2].components.back().fields;
    if (fields[0].value != 8 || fields[1].value != 4) return fail("Coincident component override lost");
    auto root = local.duplicate(0);
    if (root < 0 || !local.objects[root + 1].originNode) return fail("Origin clone lost child links");
    return apply(reordered, reordered);
}

inline Status checkPanelOwnership() {
    PanelStage panel;
    if (auto s = panel.open(R"({"base":{},"other":{},"child":{"parent":"base"}})"); !s) return s;
    PreviewContext context;
    context.focus = "base";
    Box view{0, 0, 500, 500};
    auto base = context("base", Box{0, 0, 100, 100}, 1);
    auto other = context("other", Box{5, 5, 20, 20}, 1);
    auto child = context("child", Box{5, 5, 20, 20}, 1);
    context.paint(other, 0, 1);
    context.paint(child, 1, 2);
    context.paint(base, 2, 3);
    unsigned id = 0;
    for (auto& item : panel.items())
        if (item.text == "base") id = item.id;
    if (!id) return fail("Missing panel root");
    panel.projectBounds(view, context, 0, 0, id);
    panel.collect(id);
    GameFrame frame;
    if (!frame.fill(5, 5, 20, 20, 0xffffff)) return fail("Panel draw");
    auto& command = frame.frame().commands[0];
    if (panel.contains(command, view, 0) || !panel.contains(command, view, 1) ||
        !panel.contains(command, view, 2))
        return fail("Isolate mixed overlapping widgets");
    context.spans.clear();
    context.regions.pop_back();
    panel.projectBounds(view, context, 0, 0, id);
    panel.collect(id);
    if (panel.contains(command, view, 0)) return fail("Untagged sibling leaked into Isolate");
    PanelStage shifted;
    if (auto s = shifted.open(R"({"label":{"position":[-60,0],"color":"#ff0000ff"}})"); !s) return s;
    if (auto s = shifted.prepare(view); !s) return s;
    for (unsigned root : {0u, 1u}) {
        frame.begin();
        if (auto s = shifted.draw(frame, view, [](auto) { return true; }, root); !s) return s;
        auto result = frame.frame();
        if (result.count != 1 || result.commands[0].points[0].x != (root ? -60 : 0))
            return fail("Widget clipped before Isolate projection");
    }
    WidgetSource source;
    source.load(R"({"Box":{}})", false, true);
    std::string value;
    WidgetFields::each(source, 0, [&](std::string key, std::string fallback = {}) {
        if (key == "color") value = source.value(0, key, fallback);
    });
    UI::WidgetLayout layout;
    for (auto& option : StageField::palette(value)) {
        auto patched = source.patch(0, {{"color", option.second}});
        if (!patched || !layout.load(*patched)) return fail("Palette generated an invalid named color");
    }
    if (StageField::palette("#abcdef80").front().second != "#ffffff80")
        return fail("Palette changed alpha");
    return {};
}
}
