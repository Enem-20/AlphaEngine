#pragma once
#include "SpriteEditor.hpp"

namespace Editor {
struct SpritePanel {
    static Status timeline(SpriteEditor &e, GameFrame &frame, Surface &ui, Box &box) {
        if (box.h < 120 || box.w < 120) return {};
        box.h -= 72;
        int y = box.y + box.h;
        int slots = std::max(1, (box.w - 56) / 60);
        int first = int(e.selected()) / slots * slots;
        if (!frame.fill(box.x, y, box.w, 72, ui.color(Palette::inset))) return fail("Cannot draw frame strip");
        if (ui.button({box.x + 2, y + 6, 22, 56}, "<", false, first > 0)) e.select(first - 1);
        if (ui.button({box.x + box.w - 24, y + 6, 22, 56}, ">", false, first + slots < int(e.count())))
            e.select(first + slots);
        auto clip = e.clip();
        for (int i = 0; i < slots && first + i < int(e.count()); ++i) {
            unsigned n = first + i;
            Box tile{box.x + 28 + i * 60, y + 4, 56, 64};
            if (ui.click(tile)) e.select(n);
            auto cell = clip.frames[n];
            float k = std::min(50.f / cell.w, 40.f / cell.h);
            SpriteClip thumb{clip.texture, clip.width, clip.height, {}, clip.frames + n, 1};
            if (!thumb.draw(frame, 0, tile.x + 28, y + 27, cell.w, cell.h, k, 0, 0xffffff))
                return fail("Cannot preview frame");
            ui.outline(tile, n == e.selected() ? Palette::handle : Palette::button);
            ui.text({tile.x, y + 46, 56, 20}, std::to_string(n + 1), Palette::secondary, true);
        }
        return {};
    }
    static Status preview(SpriteEditor &e, GameFrame &frame, Box box) {
        auto clip = e.clip();
        bool resize = e.tab == SpriteEditor::Borders;
        float w = resize ? e.previewWidth : clip.frames[0].w;
        float h = resize ? e.previewHeight : clip.frames[0].h;
        auto [widest, tallest] = e.extent();
        float maxW = resize ? w : widest, maxH = resize ? h : tallest;
        float k = std::min((box.w - 12) / maxW, (box.h - 12) / maxH) * .86f;
        float x = box.x + box.w * .5f + (clip.settings.pivotX * .001f - .5f) * maxW * k;
        float y = box.y + box.h * .5f + (clip.settings.pivotY * .001f - .5f) * maxH * k;
        if (resize) {
            clip.frames += e.selected();
            clip.count = 1;
        }
        if (!clip.draw(frame, resize ? 0 : e.selected(), x, y, w, h, k, 0, 0xffffff))
            return fail("Cannot preview sprite");
        return {};
    }
    static void inspector(SpriteEditor &e, Surface &ui, int x, int w, auto &&field, auto &&save, auto &&slice) {
        auto b = e.region();
        auto s = e.settings();
        auto button = [&](int y, int i, int n, const char *text, bool active = false, bool enabled = true) {
            return ui.button({x + i * w / n, y, w / n - 2, 25}, text, active, enabled);
        };
        field(164, "Name", e.name, "Sprite Name");
        const char *modes[]{"Slice", "Pivot", "9-slice", "Anim"};
        for (int i = 0; i < 4; ++i)
            if (button(194, i, 4, modes[i], e.tab == i)) {
                e.select(e.selected());
                e.tab = SpriteEditor::Tab(i);
                e.grid = e.stretched = false;
            }
        int end = 0;
        if (e.tab == SpriteEditor::Slice) {
            field(226, "X", std::to_string(b.x), "Sprite X");
            field(254, "Y", std::to_string(b.y), "Sprite Y");
            field(282, "Width", std::to_string(b.w), "Sprite Width");
            field(310, "Height", std::to_string(b.h), "Sprite Height");
            if (button(340, 0, 2, "Full image")) e.reset();
            if (button(340, 1, 2, "Grid", e.grid)) e.grid = !e.grid;
            field(370, "Alpha", std::to_string(e.threshold), "Sprite Alpha");
            if (button(400, 0, 2, "Auto slice")) slice(true);
            if (button(400, 1, 2, "Grid frames")) slice(false);
            end = 432;
        } else if (e.tab == SpriteEditor::Pivot) {
            auto number = [](int n) { return std::to_string(n * .001).substr(0, 5); };
            field(226, "Pivot X", number(s.pivotX), "Sprite Pivot X");
            field(254, "Pivot Y", number(s.pivotY), "Sprite Pivot Y");
            for (int i = 0; i < 9; ++i) {
                int px = (i % 3) * 500, py = (i / 3) * 500;
                if (button(288 + i / 3 * 28, i % 3, 3, "+", px == s.pivotX && py == s.pivotY)) e.pivot(px, py);
            }
            ui.text({x, 376, w, 24}, "Drag pivot. Top left = 0, 0");
            end = 406;
        } else if (e.tab == SpriteEditor::Borders) {
            field(226, "Left", std::to_string(s.left), "Sprite Left");
            field(254, "Right", std::to_string(s.right), "Sprite Right");
            field(282, "Top", std::to_string(s.top), "Sprite Top");
            field(310, "Bottom", std::to_string(s.bottom), "Sprite Bottom");
            if (button(340, 0, 2, "Clear")) e.clearBorders();
            if (button(340, 1, 2, "Preview", e.stretched)) e.stretched = !e.stretched;
            field(370, "Preview W", std::to_string(e.previewWidth), "Sprite Preview W");
            field(398, "Preview H", std::to_string(e.previewHeight), "Sprite Preview H");
            end = 432;
        } else {
            field(226, "FPS", std::to_string(s.fps), "Sprite FPS");
            field(254, "Frame", std::to_string(e.selected() + 1), "Sprite Frame");
            if (button(286, 0, 3, e.playing ? "Pause" : "Play", e.playing, e.count() > 1)) e.play();
            if (button(286, 1, 3, "Stop")) e.select(0);
            if (button(286, 2, 3, "Loop", s.loop)) e.loop();
            if (button(316, 0, 2, "Move left", false, e.selected() > 0)) e.move(-1);
            if (button(316, 1, 2, "Move right", false, e.selected() + 1 < e.count())) e.move(1);
            if (button(346, 0, 2, "Duplicate", false, e.count() < SpriteData::limit)) e.insert();
            if (button(346, 1, 2, "Remove", false, e.count() > 1)) e.remove();
            if (button(378, 0, 1, "Export separate sprites", false, e.count() > 1)) return save(false, true);
            end = 406;
        }
        ui.text({x, end, w, 23}, "Frame " + std::to_string(e.selected() + 1) + " / " + std::to_string(e.count()),
                Palette::secondary);
        if (button(end + 26, 0, 1, e.grid ? "Save grid" : e.count() > 1 ? "Save animation" : "Save sprite", true))
            return save(false);
        if (button(end + 56, 0, 1, "Add to scene", false, !e.grid)) return save(true);
    }
};
}
