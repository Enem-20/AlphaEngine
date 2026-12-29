#pragma once

#include "SceneNavigation.hpp"
#include "EditorProject.hpp"
#include "TransformTool.hpp"

namespace Editor {

struct WorkspaceChrome {
    struct Status {
        bool pending, dirty, playing, graph;
        const Scene& scene;
        TransformTool::Mode mode;

        const char* message() const {
            if (pending)
                return "Unsaved assets    Ctrl + Shift + S   Save all";
            return dirty ? "Modified    assets/scenes.json" : "assets/scenes.json";
        }
        const char* hint(const Navigation& navigation) const {
            if (graph)
                return "RMB  Menu    MMB  Pan    Wheel  Zoom    F  Focus    Home  Fit    PgUp / PgDn  Dialogue";
            if (!navigation.moving() && mode == TransformTool::Mode::Rotate)
                return scene.spatial() ? "Rotate gizmo   X / Y / Z   Axis   W / R   Move / Scale   T   Gizmo   S   Snap   [ ]   Step"
                               : "Rotate gizmo   W / R   Move / Scale   T   Gizmo   S   Snap   [ ]   Step";
            if (!navigation.moving() && mode == TransformTool::Mode::Scale)
                return "Scale gizmo   W / E   Move / Rotate   T   Gizmo   S   Snap   [ ]   Step";
            if (navigation.mode == Navigation::Look)
                return "WASD   Move      Q / E   Down / Up      Shift   Fast      Release RMB   Exit";
            if (scene.spatial())
                return "RMB  Menu    RMB drag  Fly    MMB  Pan    Alt + LMB  Orbit    Wheel  Zoom    F  Focus    Home  Reset";
            return "RMB  Menu    MMB / RMB drag  Pan    Wheel  Zoom    F  Focus    T  Gizmo    S  Snap    [ ]  Step    Home  Fit";
        }
    };

    static void statusBar(Surface& ui, Status status, const Navigation& navigation, bool overScene, unsigned dim, int reserve) {
        const int y = ui.height - 22;
        ui.fill({0, y, ui.width, 22}, Palette::field);
        const int right = ui.width - reserve;
        ui.text({10, y, right - 20, 22}, status.message(), dim);
        if (!status.playing && right >= (status.pending ? 1010 : 900) && (navigation.moving() || overScene))
            ui.text({right - 710, y, 705, 22}, status.hint(navigation), dim, true);
    }

    static unsigned layoutFill(unsigned color) {
        switch (color) {
        case 0x383838: return Palette::panel;
        case 0x303030: return Palette::background;
        case 0x404040: return Palette::button;
        case 0x325c87:
        case 0x325d89: return Palette::accent;
        default: return color;
        }
    }

    static unsigned layoutText(unsigned color) {
        return color == 0xd0d0d0 || color == 0xe0e0e0 ? Palette::text : color;
    }

    static void navigation(Surface& ui, Box area, auto& script, bool enabled) {
        if (area.w < 48 || area.h < 16) return;
        for (bool forward : {false, true}) {
            const int step = area.w / 2;
            Box button{area.x + (forward ? step : 0), area.y, step - 2, area.h};
            const bool available = enabled && script.canTravel(forward);
            if (available && ui.hover(button)) {
                ui.cursor(button, CursorShape::Hand);
                ui.fill(button, Palette::hover);
            }
            const int x = button.x + button.w / 2, y = button.y + button.h / 2;
            const auto color = available ? Palette::text : Palette::disabled;
            ui.fill({x - 6, y - 1, 13, 2}, color);
            for (int i = 1; i <= 5; ++i) {
                const int edge = x + (forward ? 6 - i : i - 7);
                ui.fill({edge, y - i - 1, 2, 2}, color);
                ui.fill({edge, y + i - 1, 2, 2}, color);
            }
            if (available && ui.click(button)) script.travel(forward);
        }
    }

    static void controls(Surface& ui, const auto& items, Box nav, auto& script, bool enabled, Box covered = {}) {
        for (const auto& item : items) {
            auto b = item.box;
            // A docked preview uses the frame layer below the editor UI.
            // Do not paint the original Lua tabs or their background over it.
            if (covered.w && covered.contains(b.x + b.w / 2, b.y + b.h / 2)) continue;
            const bool hover = ui.hover(b);
            if (item.kind == "Button") {
                if (item.color < 0)
                    ui.button(b, item.text, item.active, item.enabled);
                else {
                    ui.rawFill(b, item.color);
                    ui.outline(b, hover ? 0xffffff : Palette::border);
                    ui.text(b, item.text, item.enabled ? Palette::text : Palette::disabled, true);
                }
            } else if (item.kind == "Label") {
                // Older project layouts reserve a single toolbar label for the project title.
                if (!nav.w && b.y >= 0 && b.y < 38 && b.w >= 140 && item.text == project.name) {
                    nav = {b.x, b.y, 56, b.h};
                    b.x += 60;
                    b.w -= 60;
                }
                ui.text(b, item.text, item.color < 0 ? Palette::text : layoutText(item.color), item.center);
            } else if (item.kind == "Fill")
                ui.fill(b, item.color < 0 ? Palette::background : layoutFill(item.color));
            else if (item.kind == "Outline")
                ui.outline(b, item.color < 0 ? Palette::border : layoutFill(item.color));
            else if (item.kind == "Divider")
                ui.fill(b, hover ? Palette::focus : Palette::border);
        }
        navigation(ui, nav, script, enabled);
    }
};
}
