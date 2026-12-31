#pragma once

#include "SceneController.hpp"
#include "ScenePalette.hpp"

namespace Editor {
inline Status checkSceneToolbar(Surface& ui) {
    {
        Document target({});
        SceneEdits edits{target};
        for (auto action : {HierarchyAction::Pyramid, HierarchyAction::PointLight, HierarchyAction::ReflectionProbe}) {
            auto item = ScenePalette::create(action);
            item.x = 150;
            auto added = ScenePalette::insert(edits, std::move(item));
            if (!added) return fail(added.error());
        }
        auto& items = target.edit.scene().objects;
        if (items.size() != 4 || !items.front().hasCamera() || items[1].parts.shape != "Pyramid" ||
            items[2].x != 150 || items[2].bits("Light3D", "kind", 0) != Light3D::Point ||
            items[3].components.front().type != "ReflectionProbe3D")
            return fail("Incorrect palette object or missing camera");
        Authoring::SceneLighting lights;
        if (auto ok = lights.prepare(items, ~0u); !ok) return ok;
        target.undo();
        if (target.edit.scene().objects.size() != 3) return fail("Palette undo removed the wrong objects");
    }
    WorldStepLabels units;
    if (units.get(1, "")[4] != "0.25" || units.get(1, "m")[4] != "0.25 m" ||
        units.get(2.5, "ft")[1] != "0.0625 ft" || units.get(2, "ft")[1] != "0.05 ft")
        return fail("World step labels ignored unit scale or alias");
    for (bool spatial : {false, true})
        for (bool title : {false, true})
            for (int width = 180; width <= 960; ++width) {
                Box region{78, 50, width, 31};
                auto bar = SceneToolbar::layout(region, spatial, title);
                int end = region.x + bar.title;
                if (!bar.step.w || !bar.snap.w || (!title && (!bar.camera.w || !bar.focus.w)) ||
                    (width >= 600 && !bar.tools.w) || (title && bar.title < 88))
                    return fail("Scene toolbar lost controls after resizing");
                for (auto box : {bar.tools, bar.focus, bar.camera, bar.grid, bar.snap, bar.step}) {
                    if (!box.w) continue;
                    if (box.x < end || box.x + box.w > region.x + width)
                        return fail("Overlapping scene toolbar controls");
                    end = box.x + box.w;
                }
                if (bar.dialogue.w && bar.dialogue.x < bar.focus.x + bar.focus.w)
                    return fail("Dialogue controls overlap Focus");
            }
    for (bool collider : {false,true})
        for (int width=320;width<1000;++width) {
            Box region{20,30,width,31};
            auto bar=SceneToolbar::layout(region,true,false,collider,true);
            int end=region.x+bar.title;
            for (auto box:{bar.tools,bar.collider,bar.bake,bar.clearBake,bar.focus,bar.camera,bar.snap,bar.step}) {
                if (!box.w) continue;
                if (box.x<end || box.x+box.w>region.x+width) return fail("Overlapping lighting controls");
                end=box.x+box.w;
            }
            if (width>=800 && (!bar.bake.w || !bar.clearBake.w || (collider && !bar.collider.w)))
                return fail("Lighting controls missing in spatial toolbar");
        }
    Document document("snap.json", true);
    auto& edit = document.edit;
    edit.scene().append({"Camera", "Camera", 0, 0, 60, 100, "#ffffff", 500});
    edit.scene().append({"Cube", "Cube", 0, 0, 100, 100, "#ffffff"});
    edit.scene().append({"Overlay", "Rectangle", 80, 80, 45, 60, "#ffffff"});
    SceneController scene(document, ui);
    using Key = Alpha::Engine::Key;
    auto key = [&](Key k) { return scene.shortcut([&](Key code) { return code == k; }); };
    auto click = [&](Box SceneToolbar::*field) {
        const auto bar = scene.toolbar({30, 80, 600, 31}, true, false);
        const auto box = bar.*field;
        ui.begin(nullptr);
        ui.mouse = {.x = float(box.x + 12), .y = float(box.y + 11), .pressed = true, .inside = true};
        scene.beginToolbar();
        scene.controls(bar, [](Box) { return false; });
        return box;
    };
    auto choose = [&](int row) {
        const auto box = click(&SceneToolbar::step);
        if (!scene.choosingStep()) return false;
        ui.mouse.y = float(box.y + box.h + 12 + 24 * row);
        scene.drawSteps(nullptr);
        return !scene.choosingStep();
    };
    edit.select({2}, 2);
    edit.object()->components.push_back({"RigidBody2D", {{"capsule", 1}}});
    if (!click(&SceneToolbar::collider).w || scene.transform.mode() != TransformTool::Mode::Collider)
        return fail("Missing collider mode for mixed scene overlay");
    scene.transform.setMode(TransformTool::Mode::Move);
    edit.object()->components.clear();
    if (!choose(6) || scene.transform.snapMove2D() != 64 || scene.snap || !key(Key::LeftBracket) ||
        scene.transform.snapMove2D() != 32)
        return fail("Canvas snap steps and shortcuts disagree");
    click(&SceneToolbar::snap);
    if (!scene.snap || !key(Key::S) || scene.snap) return fail("Snap should toggle independently of step");
    edit.select({1}, 1);
    if (!choose(1) || scene.transform.snapMove3D() != .025f || !key(Key::RightBracket) ||
        scene.transform.snapMove3D() != .05f || scene.transform.snapMove2D() != 32)
        return fail("Changing a world step affected canvas snapping");
    if (!key(Key::E) || !choose(5) || scene.transform.snapLabel(true) != "45deg" ||
        !key(Key::R) || !choose(1) || scene.transform.snapLabel(true) != "2.5%")
        return fail("Missing rotation or scale presets");
    edit.object()->components.push_back({"Light3D",{{"baked",1}}});
    if (!click(&SceneToolbar::bake).w || !edit.object()->bits("Surface3D","baked",0))
        return fail("Scene toolbar did not bake the selected light");
    if (edit.object()->bits("Surface3D","alphaCutoff",999)!=0)
        return fail("Baked surface is missing its alpha threshold");
    for (auto& component:edit.object()->components)
        if (component.type=="Surface3D")
            for (auto& field:component.fields) if (field.name=="alphaCutoff") field.value=128;
    if (!click(&SceneToolbar::clearBake).w || edit.object()->bits("Surface3D","baked",0))
        return fail("Scene toolbar did not clear baked light");
    if (edit.object()->bits("Surface3D","alphaCutoff",0)!=128)
        return fail("Clearing baked light reset the alpha threshold");
    click(&SceneToolbar::camera);
    click(&SceneToolbar::focus);
    if (!scene.navigation.reset || !scene.navigation.focus)
        return fail("Scene camera reset or focus missing");
    auto gesture = [&](std::uint8_t button, bool alt) {
        ui.begin(nullptr);
        ui.mouse = {.x = 160, .y = 140, .inside = true};
        ui.gestures = {.pressX = 120, .pressY = 120, .pressed = button, .alt = alt};
        return scene.mouse.read(ui, {0, 0, 320, 240}, true, nullptr, 0).mode;
    };
    if (gesture(LeftButton, true) != Navigation::Orbit || gesture(RightButton, true) != Navigation::Dolly ||
        gesture(RightButton, false) != Navigation::Look || gesture(MiddleButton, false) != Navigation::Pan)
        return fail("Missing 3D camera gesture");
    auto right = [&](float x, bool press, bool held, bool spatial) {
        ui.begin(nullptr);
        ui.mouse = {.x = x, .y = 120, .inside = true};
        ui.gestures = {.pressX = 120, .pressY = 120, .pressed = std::uint8_t(press ? RightButton : 0),
                       .held = std::uint8_t(held ? RightButton : 0)};
        return scene.mouse.read(ui, {0, 0, 320, 240}, spatial, nullptr, .016f);
    };
    for (bool spatial : {false, true}) {
        auto pending = right(120, true, true, spatial);
        auto released = right(122, false, false, spatial);
        if (pending.moving() || pending.context || released.moving() || !released.context ||
            !right(120, true, false, spatial).context)
            return fail("Scene menu must wait for a stationary right release");
        right(120, true, true, spatial);
        auto drag = right(130, false, true, spatial);
        if (drag.mode != (spatial ? Navigation::Look : Navigation::Pan) || drag.dx != 10 ||
            right(120, false, false, spatial).context)
            return fail("Right drag opened a menu or lost the initial motion");
        right(120, true, true, spatial);
        scene.mouse.cancel();
        if (right(120, false, false, spatial).context) return fail("Cancelled scene menu still opened");
    }
    ui.begin(nullptr);
    return {};
}
}
