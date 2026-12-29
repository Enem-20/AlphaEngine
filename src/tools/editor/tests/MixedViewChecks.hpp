#pragma once
#include "SceneController.hpp"

namespace Editor {
inline Status checkMixedView(Runtime& runtime, Surface& ui) {
    Document document("mixed.json", true);
    auto& edit = document.edit;
    auto& scene = edit.scene();
    scene.canvasWidth = 320;
    scene.canvasHeight = 240;
    scene.objects = {
        {.name = "Camera", .parts = "Camera", .width = 60, .height = 100, .color = "#ffffff", .z = 500, .id = 1},
        {.name = "Cube", .parts = "Cube", .width = 100, .height = 100, .color = "#ff0011", .id = 2},
        {.name = "Overlay", .parts = "Rectangle", .x = 160, .y = 120, .width = 30, .height = 24,
         .color = "#e5b390", .id = 3, .parent = 2},
        {.name = "Point", .parts = "Empty2D", .x = 30, .y = 40, .width = 1, .height = 1,
         .color = "#ffffff", .id = 4, .parent = 5},
        {.name = "Pivot", .parts = "Empty3D", .x = 180, .width = 100, .height = 100,
         .color = "#ffffff", .id = 5, .parent = 3}};
    SceneController view(document, ui);
    PreviewTiles tiles;
    view.area = {0, 0, 320, 240};
    auto frame = [&](float x, float y, bool press, bool held, bool release, float wheel = 0, bool context = false) {
        runtime.draw().begin();
        ui.begin(nullptr);
        ui.mouse = {.x = x, .y = y, .down = held, .pressed = press, .released = release, .inside = true};
        view.navigation = {.wheel = wheel, .x = x, .y = y, .context = context};
        bool styled{};
        auto select = [&](int i, bool) {
            view.transform.cancel();
            view.canvasView.cancel();
            edit.select({i}, i);
        };
        auto group = [&](std::vector<int> indices, int active, int anchor) {
            edit.select(std::move(indices), active, anchor);
        };
        return view.drawWorld(runtime, {0, 0, 320, 240}, tiles, select, group,
                              [](const auto&) -> const Material* { return nullptr; }, styled,
                              [](const Object&) -> const SpriteClip* { return nullptr; });
    };
    auto tap = [&](float x, float y, int expected) -> Status {
        if (auto result = frame(x, y, true, true, false); !result) return result;
        if (auto result = frame(x, y, false, false, true); !result) return result;
        if (edit.index != expected) return fail("Mixed scene picked the wrong object at " + std::to_string(int(x)));
        return {};
    };
    auto drag = [&](float x, float y, float endX, float endY) -> Status {
        if (auto result = frame(x, y, true, true, false); !result) return result;
        if (auto result = frame(endX, endY, false, true, false); !result) return result;
        return frame(endX, endY, false, false, true);
    };
    if (auto status = frame(0, 0, false, false, false); !status) return status;
    auto commands = runtime.draw().frame();
    if (commands.count < 2 || commands.commands[commands.count - 1].color != 0xe5b390)
        return fail("2D overlay must follow the 3D pass");
    scene.objects[0].components.push_back({"CameraView", {{"mask", 1}}});
    scene.objects[2].components.push_back({"RenderMask", {{"bits", 2}}});
    if (auto status = frame(0, 0, false, false, false); !status) return status;
    const auto masked = runtime.draw().frame();
    for (unsigned i = 0; i < masked.count; ++i)
        if (masked.commands[i].color == 0xe5b390) return fail("Camera mask did not hide the overlay");
    scene.objects[0].components.front().fields.front().value = 3;
    auto menu = [&](float x, float y, int expected) -> Status {
        if (auto status = frame(x, y, false, false, false, 0, true); !status) return status;
        if (edit.index != expected || view.transform.dragging() || view.canvasView.dragging() ||
            view.world.marquee().active() || view.world.camera().detached())
            return fail("Mixed scene context picked the wrong layer or started a drag");
        return {};
    };
    if (auto status = menu(160, 120, 2); !status) return status;
    if (auto status = menu(160, 120, 2); !status) return status;
    if (auto status = menu(235, 120, 4); !status) return status;
    if (auto status = menu(30, 40, 3); !status) return status;
    if (auto status = menu(300, 200, -1); !status) return status;
    if (auto status = tap(160, 120, 2); !status) return status;
    if (view.spatialNavigation()) return fail("Overlay selected 3D navigation");
    view.transform.toggleGizmo();
    scene.objects[2].x = 85;
    if (auto status = menu(160, 120, 1); !status) return status;
    if (auto status = menu(160, 120, 1); !status) return status;
    if (auto status = tap(160, 120, 1); !status) return status;
    if (!view.spatialNavigation()) return fail("Cube selected 2D navigation");
    if (auto status = tap(30, 40, 3); !status) return status;
    if (auto status = tap(235, 120, 4); !status) return status;
    if (auto status = drag(50, 75, 185, 148); !status) return status;
    if (!edit.selected(1) || !edit.selected(2) || edit.selection().size() != 2)
        return fail("Mixed marquee did not include both layers");
    if (auto status = drag(85, 120, 110, 120); !status) return status;
    if (scene.objects[2].x != 110 || scene.objects[1].x != 0 || scene.objects[3].x != 30 || scene.objects[4].x != 180)
        return fail("Transform crossed a 2D/3D boundary");
    if (auto status = frame(110, 120, false, false, false, 1); !status) return status;
    if (view.canvasView.canvas.zoom <= 1 || view.world.camera().detached()) return fail("Canvas zoom moved the camera");
    if (auto status = tap(178, 120, 1); !status) return status;
    scene.objects[0].components.push_back({"Camera3D", {{"verticalFov", 90}}});
    if (auto status = tap(178, 120, -1); !status) return status;
    if (auto status = tap(160, 120, 1); !status) return status;
    view.transform.toggleGizmo();
    if (auto status = drag(160, 120, 174, 120); !status) return status;
    if (!scene.objects[1].x || scene.objects[2].x != 110 || scene.objects[4].x != 180)
        return fail("3D gizmo moved a child across the overlay");
    if (auto status = frame(160, 120, false, false, false, 1); !status) return status;
    if (!view.world.camera().detached()) return fail("World zoom did not move the camera");
    runtime.draw().begin();
    ui.begin(nullptr);
    return {};
}
}
