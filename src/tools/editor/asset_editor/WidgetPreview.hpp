#pragma once
#include "WidgetIsolation.hpp"

namespace Editor {
struct WidgetPreview {
    PreviewContext context;
    struct Result {
        unsigned start;
        bool projected, inactive;
    };
    template<class Render>
    Result draw(Surface& ui, GameFrame& frame, Box region, Box view, float dt, PanelStage* panel,
                const WidgetIsolation& isolation, unsigned root, bool testing, bool layoutOnly,
                const auto& path, const std::string& code, Render& preview) {
        bool projected = false;
        const auto start = frame.frame().count;
        if constexpr (!std::is_same_v<Render, std::nullptr_t>) {
            if (panel && !layoutOnly) {
                context.regions.clear();
                context.spans.clear();
                auto pointer = isolation.pointer(ui);
                context.interactive =
                    testing && (!root || (pointer.inside && panel->hit(int(pointer.x) - view.x,
                                                                          int(pointer.y) - view.y, root)));
                context.dt = dt;
                int left = region.w > 716 ? 530 : 425;
                auto original = ui.mouse;
                if (context.interactive && root) ui.mouse = pointer;
                projected =
                    preview(path, code, view, Box{region.x + 5 + left, region.y + 4, region.w - left - 6, 23}, context);
                ui.mouse = original;
            }
        }
        bool inactive = false;
        if (projected && root && context.regions.empty()) {
            frame.filterFrom(start, [](auto&) { return false; });
            projected = false;
        }
        if (projected && !context.regions.empty()) {
            panel->projectBounds(view, context, int(ui.mouse.x) - view.x, int(ui.mouse.y) - view.y,
                                  root);
            if (root && !panel->count()) {
                frame.filterFrom(start, [](auto&) { return false; });
                projected = false;
                inactive = true;
            }
        }
        return {start, projected, inactive};
    }
};
}
