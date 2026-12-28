#pragma once

#include "Dropdown.hpp"

namespace Editor {
inline Status checkDropdown(Surface& ui) {
    Dropdown menu;
    constexpr Box trigger{20, 10, 160, 20};
    constexpr std::string_view choices[]{"A","B","C","D","E","F","G","H","I","J",
                                         "K","L","M","N","O","P","Q","R","S","T"};
    int first{}, width{}, visible{};
    auto draw = [&](PointerState pointer, int wheel = 0, int count = 20) {
        ui.begin(nullptr);
        ui.height = 132;
        ui.mouse = pointer;
        ui.gestures.wheelX = 90;
        ui.gestures.wheelY = 40;
        ui.gestures.rows = wheel;
        first = count;
        visible = 0;
        return menu.draw(ui, std::span(choices).first(count), 0, nullptr, [&](Box row, int i) {
            first = std::min(first, i);
            width = row.w;
            ++visible;
            return 12;
        });
    };
    menu.open(trigger, 0);
    draw({}, 0, 3);
    const int compact = width;
    if (visible != 3 || compact != trigger.w - 2) return fail("Short dropdown lost label space");
    menu.open(trigger, 0);
    if (draw({.x=185,.y=38,.down=true,.pressed=true,.inside=true}) != -1 ||
        !menu.active() || width != compact || first != 0 || visible != 4)
        return fail("Clicking the dropdown thumb changed the selection or label width");
    draw({.x=75,.y=150,.down=true,.inside=true});
    if (!menu.active() || first != 16) return fail("Dropdown drag outside track failed");
    draw({.x=75,.y=40,.inside=true}, -3);
    if (first != 13 || menu.highlighted() != 13) return fail("Dropdown wheel or drag release failed");
    draw({.x=185,.y=31,.pressed=true,.inside=true});
    if (!menu.active() || first != 0) return fail("Dropdown track did not scroll to start");
    draw({});
    if (draw({.x=65,.y=63,.pressed=true,.inside=true}) != 1 || menu.active())
        return fail("Dropdown option after scrolling failed");
    DropdownList list;
    list.open(0);
    auto move = [&](Key key, int row, int top) {
        ui.begin(nullptr);
        list.key(key);
        list.draw(ui, {20, 31, 160, 96}, 4, 20);
        return list.highlighted() == row && list.first() == top;
    };
    if (!move(Key::Up, 19, 16) || !move(Key::Down, 0, 0) || !move(Key::PageDown, 4, 1) ||
        !move(Key::End, 19, 16) || !move(Key::PageUp, 15, 15) || !move(Key::Home, 0, 0))
        return fail("Dropdown keyboard scrolling failed");
    list.open(617);
    ui.mouse = {.x=175, .y=80, .down=true, .pressed=true, .inside=true};
    list.draw(ui, {20, 31, 160, 96}, 4, 1000);
    if (!list.dragging() || list.first() != 617) return fail("Long dropdown jumped when grabbing thumb");
    ui.begin(nullptr);
    return {};
}
}
