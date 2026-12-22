#pragma once

#include <Alpha/Engine/UI.hpp>
#include <Alpha/Engine/Module.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace Alpha::Engine::UI::interaction {

using Id = std::uint64_t;

struct Area {
    float x{}, y{}, width{}, height{};
    bool operator==(const Area&) const = default;
    bool contains(float px, float py) const {
        return px >= x && py >= y && px < x + width && py < y + height;
    }
    Area intersect(const Area& other) const {
        const float left = std::max(x, other.x), top = std::max(y, other.y);
        return {left, top, std::min(x + width, other.x + other.width) - left,
                         std::min(y + height, other.y + other.height) - top};
    }
    bool valid() const {
        return std::isfinite(x) && std::isfinite(y) && std::isfinite(x + width) && std::isfinite(y + height);
    }
};

struct Box {
    Area area, clip;
    float scale = 1;
    WindowId window{};
    int canvasOrder{};
    std::int64_t order{};
    std::size_t depth{};
};

struct Node {
    Id id;
    const Canvas* canvas;
    const RectTransform* rect;
    const Image* image;
    const Text* text;
    Button* button;
    const ProgressBar* bar;
    Slider* slider;
    bool active;
    Box box{};
    enum { New, Visiting, Done } state = New;
};

struct Input {
    struct Navigation {
        bool previous{}, next{}, activate{};
        int adjustment{};
    } keys;
    PointerState mouse{};
    Id capture{}, focus{}, hovered{};
    bool focused{}, used{};
    std::vector<Node*> controls;
};

inline void interact(Input& input) {
    auto& list = input.controls;
    if (list.empty()) { input.capture = input.focus = 0; return; }
    const auto& m = input.mouse;
    auto find = [&](Id target) { return std::ranges::find(list, target, &Node::id); };
    if (!input.focused || (input.capture && find(input.capture) == list.end())) input.capture = 0;
    if (input.focus && find(input.focus) == list.end()) input.focus = 0;
    auto hit = [&](float x, float y, bool inside) -> Id {
        if (!inside) return 0;
        for (auto it = list.rbegin(); it != list.rend(); ++it) {
            const auto& box = (*it)->box;
            if (box.area.intersect(box.clip).contains(x, y)) return (*it)->id;
        }
        return 0;
    };
    input.hovered = hit(m.x, m.y, m.inside);
    auto drag = [&](float x) {
        if (!input.capture) return;
        auto* n = *find(input.capture);
        if (n->slider) n->slider->value = (x - n->box.area.x) / n->box.area.width;
    };
    Id clicked{};
    auto release = [&] {
        drag(m.hasEdgePositions ? m.releaseX : m.x);
        auto target = m.hasEdgePositions ? hit(m.releaseX, m.releaseY, m.releaseInside) : input.hovered;
        if (target == input.capture) clicked = target;
        input.capture = 0;
    };
    if (m.released && m.down) release();
    if (input.focused && m.pressed)
        input.capture = input.focus = m.hasEdgePositions ? hit(m.pressX, m.pressY, m.pressInside) : input.hovered;
    if (m.released && !m.down) release();
    if (m.down) drag(m.x);
    else input.capture = 0;
    const auto [back, next, activate, adjustment] = input.keys;
    if (back || next) {
        auto item = find(input.focus);
        if (back) {
            if (item == list.begin()) item = list.end();
            --item;
        } else if (item == list.end() || ++item == list.end()) item = list.begin();
        input.focus = (*item)->id;
    } else if (activate && !input.focus) input.focus = list.front()->id;
    for (auto* n : list) {
        if (n->slider) {
            auto& slider = *n->slider;
            if (input.focus == n->id)
                slider.value += adjustment * slider.step;
            slider.value = std::clamp(slider.value, 0.f, 1.f);
            continue;
        }
        auto& b = *n->button;
        b.hovered = input.hovered == n->id;
        b.focused = input.focused && input.focus == n->id;
        b.pressed = input.capture == n->id && m.down;
        b.clicked = clicked == n->id || (b.focused && activate);
    }
}

}
