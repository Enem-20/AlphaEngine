#pragma once
#include "Workspace.hpp"

namespace Editor {
inline Status checkOriginLinks() {
    using Property = Alpha::Engine::Levels::Property;
    const std::vector<Property> fieldsBefore{{"amount", 12.5}, {"guid", 0, "18446744073709551615"},
                                             {"path", 0, "models/actor.obj"}, {"title", 0, ""}};
    auto encoded = serialize(fieldsBefore, "json");
    if (!encoded) return fail(encoded.error());
    auto restored = deserialize<std::vector<Property>>(*encoded, "json");
    if (!restored || fieldsBefore != *restored) return fail("Typed component fields lost in scene JSON");
    auto wide = deserialize<Property>(R"({"name":"id","value":9007199254740993})", "json");
    if (!wide || wide->text != "9007199254740993") return fail("Large integer lost precision");
    if (deserialize<Property>(R"({"name":"id","value":{}})", "json"))
        return fail("Unsupported component value accepted");
    Scene base{"Origin", {}};
    base.append({"Root", "Rectangle", 50, 50, 10, 10, "#ffffff"});
    base.append({"Child", "Rectangle", 60, 60, 10, 10, "#ffffff"}, 0);
    base.append({"Other", "Rectangle", 70, 60, 10, 10, "#ffffff"}, 0);
    base.objects[1].components.push_back({"Preview", {{"left", 1}, {"right", 2}, {"title", 0, "Base"}}});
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
    auto original = local;
    {
        auto edited = base;
        edited.objects[1].components.back().fields[2].text = "Incoming";
        local.objects[1].components.back().fields[2].text = "Local";
        if (auto s = apply(base, edited); !s) return s;
        if (local.objects[1].components.back().fields[2].text != "Local" ||
            !local.objects[1].originOverrides.empty()) return fail("Distinct Origin texts treated as equal");
        local = original;
        auto removed = base;
        removed.objects[1].components.clear();
        local.objects[1].components.clear();
        if (auto s = apply(base, removed); !s) return s;
        if (auto s = apply(removed, base); !s) return s;
        if (!local.objects[1].components.empty()) return fail("Deleted component reappeared");
        local = original;
        auto parent = base;
        parent.objects[1].parent = parent.objects[2].id;
        local.objects[1].parent = local.objects[2].id;
        if (auto s = apply(base, parent); !s) return s;
        if (auto s = apply(parent, base); !s) return s;
        if (local.objects[1].parent != local.objects[2].id) return fail("Lost local parent");
        local = original;
        std::swap(local.objects[1], local.objects[2]);
        auto expanded = base;
        expanded.append({"New", "Rectangle", 0, 0, 1, 1, "#ffffff"}, 0);
        if (auto s = apply(base, expanded); !s) return s;
        if (local.objects[1].name != "Other" || local.objects.back().name != "New")
            return fail("Local sibling order changed");
        local = original;
        auto updated = base;
        updated.objects[1].color = "#334455";
        local.objects[1].color = "#123456";
        if (auto s = apply(base, updated); !s) return s;
        local.objects[1].color = updated.objects[1].color;
        if (auto s = apply(updated, base); !s) return s;
        if (local.objects[1].color != base.objects[1].color) return fail("Manual revert did not resume inheritance");
        local = original;
    }
    int clone = local.duplicate(1);
    if (clone < 0 || local.objects[clone].originNode) return fail("Duplicated Origin child still linked");
    auto changed = base;
    changed.objects[1].color = local.objects[1].color = "#123456";
    changed.objects[1].components.back().fields[0].value = local.objects[1].components.back().fields[0].value = 8;
    changed.objects[1].components.back().fields[2].text = local.objects[1].components.back().fields[2].text = "Local";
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
    reordered.objects[1].components.back().fields[2].text = "Updated";
    std::swap(reordered.objects[1], reordered.objects[2]);
    if (auto s = apply(changed, reordered); !s) return s;
    if (local.objects[1].name != "Other" || local.objects[2].name != "Child" ||
        local.objects[2].originNode != base.objects[1].id || local.objects[clone].color != "#ffffff")
        return fail("Origin order or detached child changed");
    if (local.objects[2].color != "#123456") return fail("Coincident override lost after reload");
    auto& fields = local.objects[2].components.back().fields;
    if (fields[0].value != 8 || fields[1].value != 4 || fields[2].text != "Local")
        return fail("Coincident component override lost");
    auto root = local.duplicate(0);
    if (root < 0 || !local.objects[root + 1].originNode) return fail("Origin clone lost child links");
    return apply(reordered, reordered);
}

inline Status checkOriginSession(Document& source, const std::string& name) {
    OriginSession session;
    if (auto s = session.open(source, name); !s) return s;
    auto start = source.history().head();
    session.document.store();
    session.document.edit.scene().objects.front().name = "Pending rename";
    source.store("Unrelated scene edit");
    source.edit.scene().name = "Edited independently";
    if (auto s = session.sync(); !s) return s;
    if (session.document.edit.scene().objects.front().name != "Pending rename" ||
        source.edit.scene().name != "Edited independently" || source.edit.object()->name != "Pending rename")
        return fail("Origin or independent edit lost");
    OriginSession parallel;
    if (auto s = parallel.open(source, name); !s) return s;
    parallel.document.store();
    parallel.document.edit.scene().objects.front().name = "Incoming";
    session.document.store();
    session.document.edit.scene().objects.front().name = "Local";
    if (auto s = parallel.sync(); !s) return s;
    if (session.sync() || !session.pending() || session.document.edit.scene().objects.front().name != "Local" ||
        source.edit.object()->name != "Incoming")
        return fail("Conflicting Origin edit was silently replaced");
    if (auto s = session.sync(true); !s) return s;
    if (source.edit.object()->name != "Local") return fail("Cannot apply retained draft");
    source.checkout(start);
    return {};
}

inline Status checkOriginHistory() {
    Document doc({});
    auto& scene = doc.edit.scene();
    for (auto name : {"One","Two","Three"})
        scene.append({name, "Rectangle", 0, 0, 1, 1, "#ffffff"});
    doc.edit.select({1}, 1);
    auto first = doc.history().head();
    auto next = doc.edit;
    auto& objects = next.scene().objects;
    std::rotate(objects.begin(), objects.begin() + 1, objects.end());
    objects[0].color = "#123456";
    objects[0].originOverrides = {"color"};
    next.select({0}, 0);
    doc.applyOrigin(std::move(next));
    auto second = doc.history().head();
    for (int i = 0; i < 3; ++i) {
        doc.checkout(first);
        if (doc.edit.index != 1 || doc.edit.object()->name != "Two" ||
            doc.edit.object()->color != "#ffffff" || !doc.edit.object()->originOverrides.empty())
            return fail("Undo permutation or value");
        doc.checkout(second);
        if (doc.edit.index != 0 || doc.edit.object()->name != "Two" ||
            doc.edit.object()->color != "#123456" || doc.edit.object()->originOverrides.empty())
            return fail("Redo permutation or value");
    }
    return {};
}

inline Status checkWidgetSelectors(Surface& ui, PanelStage& panel, unsigned id) {
    WidgetIsolation isolation;
    StageField field;
    PreviewContext context;
    const Box view{0,0,600,260};
    int preset{};
    auto press = [&](PanelStage* selected, float x = 330, float y = 724) {
        ui.begin(nullptr);
        ui.mouse = {.x=x,.y=y,.pressed=true,.inside=true};
        ui.region({120,480,600,260},0,0,600,260,[&] {
            static constexpr std::string_view sizes[]{"Scene fit","320 x 240"};
            field.selector(ui,{328,4,96,23},"resolution",sizes,preset,[&](int next){ preset = next; });
            isolation.begin(ui,view,view,id,selected,context,true,false,false,field);
        });
    };
    press(nullptr,458,493);
    if (!field.choosing()) return fail("Missing preview resolution menu");
    ui.mouse.y = 544;
    field.choices(ui,nullptr);
    if (field.active() || preset != 1 || isolation.interaction()) return fail("Preview selectors interfered");
    press(nullptr);
    if (!field.choosing()) return fail("Missing widget state menu");
    ui.mouse.y = 699;
    field.choices(ui,nullptr);
    if (field.active() || isolation.interaction() != 2) return fail("Pressed state not selected above the toolbar");
    press(nullptr);
    const TextInput::Input escape[]{{{Key::Escape}, {}}};
    field.handle(escape,static_cast<Window*>(nullptr));
    if (field.active() || isolation.interaction() != 2) return fail("Escape changed the preview state");
    context.states = {"First panel state","Second panel state","Third panel state"};
    context.active = "Unavailable";
    press(&panel);
    if (!field.choosing()) return fail("Missing panel state menu");
    context.states = {"Third panel state","First panel state","Second panel state"};
    ui.mouse.y = 651;
    field.choices(ui,nullptr);
    if (field.active() || context.requested != "First panel state") return fail("Panel state changed during preview");
    context("base",Box{0,0,100,100},1);
    context("base",Box{120,0,100,100},1);
    panel.projectBounds(view,context,0,0,id);
    press(&panel,568);
    if (panel.current() != 1 || field.active()) return fail("Panel occurrence next arrow failed");
    press(&panel,478);
    if (panel.current() != 0 || field.active()) return fail("Panel occurrence previous arrow failed");
    ui.begin(nullptr);
    return {};
}

inline Status checkPanelOwnership(Surface& ui) {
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
    context.regions.clear();
    auto rootRegion = context("base", Box{0, 0, 100, 100}, 1);
    auto row = context("other", Box{5, 5, 20, 20}, 1, rootRegion);
    context.paint(row, 0, 1);
    panel.projectBounds(view, context, 0, 0, id);
    panel.collect(id);
    if (!panel.contains(command, view, 0)) return fail("Isolate lost a dynamic row");
    context.regions.clear();
    context.spans.clear();
    context.paint(context("child", Box{5, 5, 20, 20}, 1), 0, 1);
    panel.projectBounds(view, context, 0, 0, id);
    panel.collect(id);
    if (!panel.count() || !panel.contains(command, view, 0)) return fail("Unpainted container lost live content");
    PanelStage offscreen;
    if (auto s = offscreen.open(R"({"label":{"position":[-1100,0]}})"); !s) return s;
    if (auto s = offscreen.prepare(view); !s) return s;
    if (!offscreen.hit(-850, 250, 1) || offscreen.hit(-850, 250, 0)) return fail("Offscreen layout hit");
    context.regions.clear();
    context("label", Box{-1100, 0, 500, 500}, 1);
    offscreen.projectBounds(view, context, 0, 0, 1);
    if (!offscreen.hit(-850, 250, 1)) return fail("Offscreen preview hit");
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
    WidgetInspector inspector;
    StageField field;
    ui.begin(nullptr);
    ui.gestures = {.wheelX = 150, .wheelY = 200, .rows = 3};
    ui.mouse.inside = ui.mouse.pressed = true;
    ui.mouse.x = 240;
    ui.mouse.y = 150 + 126 + 182 + 30 + 3 * 28 + 10;
    inspector.draw(ui, 0, 250, field, source, 0, [](auto) -> Status { return {}; }, [](auto) -> Status { return {}; }, "Panel");
    if (!field.choosing()) return fail("Widget fields moved while all rows fit");
    field.cancel();
    ui.begin(nullptr);
    std::string value;
    WidgetFields::each(source, 0, [&](std::string key, std::string fallback = {}) {
        if (key == "color") value = source.value(0, key, fallback);
    });
    UI::WidgetLayout layout;
    for (auto& option : StageField::palette(value)) {
        auto patched = source.patch(0, {{"color", option.second}});
        if (!patched || !layout.load(*patched)) return fail("Palette generated an invalid named color");
    }
    std::string preview, committed;
    auto drawInspector = [&](int x, int y, bool pressed, bool held = false) {
        ui.begin(nullptr);
        ui.mouse.inside = true;
        ui.mouse.pressed = pressed;
        ui.mouse.down = held;
        ui.mouse.x = x;
        ui.mouse.y = y;
        inspector.draw(ui, 0, 250, field, source, 0,
            [&](auto next) -> Status { if (!next) return fail(next.error()); committed = *next; return {}; },
            [&](auto next) -> Status { if (!next) return fail(next.error()); preview = *next; return {}; }, "Panel");
    };
    drawInspector(180, 190, true);
    if (!field.choosing()) return fail("Missing theme menu");
    ui.mouse.pressed = false;
    ui.mouse.y = 241;
    field.choices(ui, nullptr);
    if (!committed.empty() || !preview.contains("Walnut") || !field.cancel() || preview != source.source())
        return fail("Hover preview or theme cancellation");
    drawInspector(140, 318, true, true);
    drawInspector(190, 318, false, true);
    if (!committed.empty() || !preview.contains("[0.5,0]") || !field.cancel() || preview != source.source())
        return fail("Position axis preview or cancellation");
    drawInspector(215, 318, true, true);
    drawInspector(240, 318, false, true);
    drawInspector(240, 318, false);
    if (!committed.contains("[0,0.25]")) return fail("Y axis edit changed X");
    if (StageField::palette("#abcdef80").front().second != "#ffffff80")
        return fail("Palette changed alpha");
    return checkWidgetSelectors(ui, panel, id);
}
}
