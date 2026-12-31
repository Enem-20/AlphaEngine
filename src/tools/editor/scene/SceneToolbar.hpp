#pragma once

#include "Surface.hpp"

namespace Editor {
struct ViewportTabs {
    enum Tab { Scene, Play };
    Tab selected{Scene};
    static constexpr Box tab(Box region, Tab which) {
        const auto width = std::min(84, region.w - 4);
        const auto scene = width * 5 / 9;
        return which == Scene ? Box{region.x + 2, region.y + 3, scene, 28}
                              : Box{region.x + 2 + scene, region.y + 3, width - scene, 28};
    }
    void draw(Surface& ui, Box region, bool enabled, auto choose) const {
        if (selected == Play && ui.click(tab(region, Scene))) choose(Scene);
        else if (selected == Scene && enabled && ui.click(tab(region, Play))) choose(Play);
        for (auto which : {Scene, Play}) {
            const auto box = tab(region, which);
            const bool available = enabled || which == Scene;
            if (available && ui.hover(box)) ui.cursor(box, CursorShape::Hand);
            const bool active = selected == which;
            if (active || (available && ui.hover(box)))
                ui.fill(box, active ? Palette::panel : Palette::hover);
            if (active) ui.fill({box.x, box.y + box.h - 2, box.w, 2}, Palette::focus);
            const bool small = region.w < 84;
            ui.text(box, which == Scene ? (small ? "S" : "Scene") : (small ? "P" : "Play"),
                    available ? Palette::text : Palette::disabled, true);
        }
    }
};

struct SceneToolbar {
    int title{};
    bool spatial{}, overlay{};
    Box tools{}, focus{}, camera{}, grid{}, snap{}, step{}, dialogue{};
    Box collider{}, bake{}, clearBake{};

    static SceneToolbar layout(Box region, bool spatial, bool keepTitle, bool collider = false, bool lighting = false) {
        SceneToolbar bar{.spatial = spatial};
        const int y = region.y + 4;
        int right = region.w - 6;
        constexpr int titleWidth = 88, focusWidth = 57, canvasWidth = 246, worldWidth = 192;
        const int full = titleWidth + focusWidth + 2 + (spatial ? worldWidth : canvasWidth);
        const int toolWidth = 172 + (collider ? 72 : 0);
        const int left = keepTitle || right >= full + (lighting ? toolWidth+140 : collider ? 244 : 0) ? titleWidth : 4;
        const int room = right - left;
        auto take = [&](int width) {
            if (right - left < width) return Box{};
            Box box{region.x + right - width, y, width, 22};
            right -= width + 2;
            return box;
        };
        const bool canvas = !spatial && room >= canvasWidth + 24;
        if (canvas)
            bar.dialogue = {region.x + right - canvasWidth, y, canvasWidth, 22};
        if (room >= 86) {
            bar.step = take(room >= canvasWidth ? 82 : room >= 210 ? 70 : 62);
            bar.snap = take(room >= canvasWidth ? 48 : room >= 190 ? 40 : 22);
        }
        if (canvas) bar.grid = take(60);
        bar.camera = take(spatial ? (right - left >= 84 ? 58 : 40) : (canvas ? 50 : 36));
        bar.focus = take(right - left >= focusWidth ? focusWidth : 22);
        if (right - left >= 172) {
            const bool showLights = lighting && right-left >= toolWidth+140;
            const int needed = showLights ? toolWidth+140 : collider && right-left >= 244 ? 244 : 172;
            const int offset = !spatial && right >= 285 + needed ? 285 : right >= 185 + needed ? 185 : left;
            bar.tools = {region.x + offset, y, 172, 22};
            if (collider && needed > 172) bar.collider = {bar.tools.x + 174, y, 70, 22};
            if (showLights) {
                bar.bake = {bar.tools.x+toolWidth+2,y,56,22};
                bar.clearBake = {bar.bake.x+58,y,80,22};
            }
            bar.title = offset;
        } else {
            bar.title = std::max(left, right);
        }
        return bar;
    }
};
}
