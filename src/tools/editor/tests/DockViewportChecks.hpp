#pragma once

#include "DockViewport.hpp"
#include "ContextMenu.hpp"
#include "Dropdown.hpp"
#include <array>

namespace Editor {
inline Status checkSubmenus(Surface& ui) {
    using Menu = ContextMenu<int>;
    const Menu::Item first[]{{"Disabled", {}, 1, false}, {"A2", {}, 2}, {"A3", {}, 3}};
    const Menu::Item second[]{{"B1", {}, 4}};
    const Menu::Item rows[]{{"A", {}, 0, true, first, 140}, {"B", {}, 0, true, second, 140},
                            {"Disabled", {}, 0, false, second, 140}, {"End", {}, 5}};
    Menu menu;
    auto draw = [&](int x, int y, bool press = false) {
        ui.begin(nullptr);
        ui.mouse = {.x=float(x), .y=float(y), .pressed=press, .inside=true};
        return menu.draw(ui, Box{0,0,600,400}, rows, 160);
    };
    menu.open(20, 20);
    // Cross the next group diagonally towards the final row of A.
    if (draw(30,30) || draw(156,58) || draw(179,64) || draw(200,74,true) != 3 || menu.active())
        return fail("Diagonal motion lost the hovered submenu");
    menu.open(20, 20);
    if (draw(30,30) || draw(30,52) || draw(200,52,true) != 4 || menu.active())
        return fail("Vertical motion did not switch menu groups");
    menu.open(20, 20);
    if (draw(30,30) || draw(30,74) || draw(200,74,true) || menu.active())
        return fail("Disabled group retained active children");
    menu.open(590, 390);
    // At the lower right the menu opens to the left, within the clip.
    if (draw(480,318,true) || !menu.active() || draw(420,340,true) != 2)
        return fail("Click failed to open a left-facing submenu");
    menu.open(20, 20);
    menu.key(MenuKey::Down, rows);
    menu.key(MenuKey::Right, rows);
    if (menu.key(MenuKey::Accept, rows) != 2) return fail("Keyboard selected a disabled child");
    menu.open(20, 20);
    menu.key(MenuKey::Down, rows);
    menu.key(MenuKey::Accept, rows);
    menu.key(MenuKey::Left, rows);
    menu.key(MenuKey::Down, rows);
    menu.key(MenuKey::Right, rows);
    if (menu.key(MenuKey::Accept, rows) != 4) return fail("Keyboard submenu navigation lost its parent");
    menu.open(20, 20);
    draw(30,30);
    if (draw(410,318,true) || menu.active()) return fail("Outside click left the submenu open");
    ui.begin(nullptr);
    return {};
}

inline Status checkDockViewport() {
    auto runtime = Runtime::create(Config{.workers = 1, .headless = true});
    if (!runtime) return fail(runtime.error());
    Surface ui(*runtime);
    auto& frame = runtime->draw();
    DockViewport dock;
    constexpr Box panel{60, 40, 410, 310};
    ui.requestedScale = 125;
    ui.begin(nullptr);
    const auto width = ui.width, height = ui.height;
    ui.mouse = {.x = 80, .y = 70, .down = true, .pressed = true, .inside = true,
                .pressX = 79, .pressY = 69, .hasEdgePositions = true, .pressInside = true};
    ui.gestures = {.wheel = 1, .wheelX = 84, .wheelY = 70, .pressX = 79, .pressY = 69,
                   .pressed = LeftButton, .held = LeftButton,
                   .files = {{"outside", 0, 0}, {"inside", 80, 70}}};
    if (!frame.fill(8, 4, 10, 8, 0)) return fail("Cannot draw workspace");
    std::array<std::uint8_t, 1024 * 2 * 4> image{};
    auto page = frame.bind({nullptr, 1024, 2, 1, image.data()});
    if (!page) return fail(page.error());
    bool local{};
    dock.draw(ui, panel, frame, [&] {
        ui.text({-20, 12, 150, 22}, "Partial label");
        const auto& g = ui.gestures;
        local = ui.width == 1024 && ui.height == 600 && ui.mouse.down && ui.mouse.pressed &&
                ui.mouse.x == 20 && ui.mouse.y == 30 && ui.mouse.pressX == 19 &&
                g.wheelX == 24 && g.wheelY == 30 && g.pressX == 19 && g.pressY == 29 &&
                g.files.size() == 1 && g.files[0].x == 20 && g.files[0].y == 30;
        ui.region({10, 20, 100, 50}, 0, 0, 100, 50, [&] {
            const auto anchor = ui.absolute({1, 1, 10, 10});
            local &= anchor.x == 11 && anchor.y == 21 && ui.mouse.x == 10 && ui.mouse.y == 10;
        });
        local &= frame.submitScreenQuad({-400, -10}, {400, 310}, 0xffffff,
                                       {64, 0, 768, 2}, {.page = *page});
        local &= frame.fill(410, 0, 50, 50, 0);
    });
    if (!local || ui.width != width || ui.height != height || ui.mouse.x != 80 || ui.gestures.files.size() != 2)
        return fail("Dock input or nested popup escaped its viewport");
    if (auto s = ui.finish(); !s) return s;
    const auto drawn = frame.frame();
    if (drawn.count != 3 || drawn.commands[0].points[0].x != 10 || drawn.commands[1].points[0].x != 75)
        return fail("Dock affected workspace commands or drew outside the panel");
    const auto& preview = drawn.commands[2];
    const auto* uv = preview.surface.material;
    if (preview.points[0].x != 75 || preview.points[0].y != 50 || preview.points[2].x != 575 ||
        preview.points[2].y != 425 || !uv || uv->offsetU != .40625f || uv->scaleU != .5f ||
        uv->offsetV != .03125f || uv->scaleV != .9375f)
        return fail("Cropped preview lost atlas coordinates or applied the display scale twice");
    bool clipped{};
    runtime->each<UI::Text, UI::RectTransform>([&](const UI::Text& label, const UI::RectTransform& rect) {
        if (label.text != "Partial label") return;
        auto* owner = runtime->findObject(rect.parent);
        auto* clip = owner ? owner->getComponent<UI::RectTransform>() : nullptr;
        clipped = clip && clip->clipChildren && clip->x == 75 && clip->width == 500 && rect.x == -25;
    });
    if (!clipped) return fail("A partially visible label shifted into the dock");

    for (bool horizontal : {true, false}) {
        frame.begin();
        ui.begin(nullptr);
        ui.mouse = {.x = 80, .y = 70, .inside = true};
        ui.gestures = {.wheel = -1, .wheelX = horizontal ? 100.f : 465.f,
                       .wheelY = horizontal ? 345.f : 70.f, .rows = 3};
        bool scrolled{};
        dock.draw(ui, panel, frame, [&] {
            scrolled = ui.mouse.x == 68 && ui.mouse.y == (horizontal ? 30 : 78) && !ui.gestures.wheel;
        });
        if (!scrolled) return fail("Dock scrollbars leaked wheel input into the document");
        if (auto s = ui.finish(); !s) return s;
    }
    // With both axes scrolled the visible content is [48,448) x [48,348).
    // A popup near its bottom right must remain clickable above the scrollbars.
    for (bool dropdown : {false, true}) {
        frame.begin();
        ui.begin(nullptr);
        ui.mouse = {.x = 344, .y = dropdown ? 278.f : 302.f, .pressed = true, .inside = true};
        bool picked{};
        dock.draw(ui, panel, frame, [&] {
            if (dropdown) {
                Dropdown list;
                constexpr std::string_view options[]{"A", "B"};
                list.open({416, 323, 80, 22}, 1);
                picked = list.draw(ui, options, 1, nullptr) == 0;
            } else {
                ContextMenu<int> menu;
                constexpr ContextMenu<int>::Item options[]{{"A", {}, 1}, {"B", {}, 2}};
                menu.open(437, 332);
                picked = menu.draw(ui, nullptr, options) == 1;
            }
        });
        if (!picked) return fail("Dock popup exceeded the visible part of its document");
        if (auto s = ui.finish(); !s) return s;
    }
    return checkSubmenus(ui);
}
}
