#pragma once

#include "SceneNavigation.hpp"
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
                return "MMB   Pan     Wheel   Zoom     F   Focus     Home   Fit     PgUp / PgDn   Dialogue";
            if (!navigation.moving() && mode == TransformTool::Mode::Rotate)
                return scene.spatial() ? "Rotate gizmo   X / Y / Z   Axis   W / R   Move / Scale   T   Gizmo   S   Snap   [ ]   Step"
                               : "Rotate gizmo   W / R   Move / Scale   T   Gizmo   S   Snap   [ ]   Step";
            if (!navigation.moving() && mode == TransformTool::Mode::Scale)
                return "Scale gizmo   W / E   Move / Rotate   T   Gizmo   S   Snap   [ ]   Step";
            if (navigation.mode == Navigation::Look)
                return "WASD   Move      Q / E   Down / Up      Shift   Fast      Release RMB   Exit";
            if (scene.spatial())
                return "Wheel   Zoom      MMB   Pan      Alt + LMB / Shift + MMB   Orbit      RMB   Fly      "
                       "F   Focus      T   Gizmo      S   Snap      [ ]   Step      Home   Reset";
            return "Wheel   Zoom      MMB / RMB   Pan      F   Focus      T   Gizmo      S   Snap      [ ]   Step      Home   Fit";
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

    static void controls(Surface& ui, const auto& items) {
        for (const auto& item : items) {
            auto b = item.box;
            const bool hover = ui.hover(b);
            if (item.kind == "Button") {
                if (item.color < 0)
                    ui.button(b, item.text, item.active, item.enabled);
                else {
                    ui.rawFill(b, item.color);
                    ui.outline(b, hover ? 0xffffff : Palette::border);
                    ui.text(b, item.text, item.enabled ? Palette::text : Palette::disabled, true);
                }
            } else if (item.kind == "Label")
                ui.text(b, item.text, item.color < 0 ? Palette::text : layoutText(item.color), item.center);
            else if (item.kind == "Fill")
                ui.fill(b, item.color < 0 ? Palette::background : layoutFill(item.color));
            else if (item.kind == "Outline")
                ui.outline(b, item.color < 0 ? Palette::border : layoutFill(item.color));
            else if (item.kind == "Divider")
                ui.fill(b, hover ? Palette::focus : Palette::border);
        }
    }
};
}
