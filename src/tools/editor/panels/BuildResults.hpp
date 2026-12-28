#pragma once

#include "BuildReport.hpp"
#include "Surface.hpp"

namespace Editor {
struct BuildResults {
    static void draw(Surface& ui, Box box, const BuildReport& report, int& offset) {
        const int height = 146;
        const int capacity = std::max(1, box.h / height);
        offset = std::clamp(offset + ui.scroll(box), 0, std::max(0, int(report.size()) - capacity));
        int y = box.y;
        for (int i = offset; i < int(report.size()) && i < offset + capacity; ++i, y += height) {
            const auto& result = report[i];
            const bool ok = result.error.empty();
            ui.fill({box.x, y, box.w, height - 8}, Palette::surface);
            int x = box.x + 14, w = box.w - 28;
            ui.text({x, y + 4, w - 100, 24}, result.label, Palette::heading);
            ui.text({x + w - 96, y + 4, 96, 24}, ok ? "Built" : "Failed", ok ? Palette::success : Palette::error, true);
            ui.text({x, y + 29, w, 22}, ok ? result.directory : result.error, ok ? Palette::secondary : Palette::error);
            if (!result.memory)
                continue;
            auto& ram = *result.memory;
            const bool exceeded = ram.free() < ram.reserve;
            ui.text({x, y + 55, w, 24}, ram.summary(), Palette::text);
            ui.fill({x, y + 84, w, 12}, Palette::field);
            int used = int(double(w) * ram.used / ram.total);
            int reserve = int(double(w) * ram.reserve / ram.total);
            ui.fill({x, y + 84, used, 12}, exceeded ? Palette::error : Palette::focus);
            if (reserve)
                ui.fill({x + w - reserve, y + 84, reserve, 12}, Palette::warning);
            ui.text({x, y + 102, w, 24}, ram.budget(), exceeded ? Palette::error : Palette::warning);
        }
    }
};
}
