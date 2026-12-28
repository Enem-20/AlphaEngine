#pragma once

#include "Surface.hpp"
#include <array>

namespace Editor {
struct FieldError {
    static void draw(Surface& ui, Box field, std::string_view message, int labelLeft = 0) {
        if (message.empty() || field.w <= 0 || field.h <= 0 || ui.width < 80) return;
        const int width = std::min(ui.width - 12, std::clamp(int(message.size()) * 8 + 24, 207, 340));
        std::array<std::string_view, 4> lines;
        int count = 0;
        while (!message.empty() && count < int(lines.size())) {
            auto n = std::min(message.size(), std::size_t((width - 20) / 8));
            if (n < message.size()) {
                if (auto split = message.rfind(' ', n); split != message.npos && split > 0) n = split;
                while (n && (static_cast<unsigned char>(message[n]) & 0xc0) == 0x80) --n;
            }
            lines[count++] = message.substr(0, n);
            message.remove_prefix(n);
            while (message.starts_with(' ')) message.remove_prefix(1);
        }
        const int height = 30 + count * 19;
        int left = (labelLeft > 0 && labelLeft < field.x ? labelLeft : field.x) - width - 6, top = field.y;
        if (left < 6) {
            left = std::clamp(field.x, 6, ui.width - width - 6);
            top = field.y + field.h + 4;
            if (top + height > ui.height) top = field.y - height - 4;
        }
        top = std::clamp(top, 4, std::max(4, ui.height - height - 4));
        ui.outline(field, Palette::error);
        ui.fill({field.x, field.y + field.h - 2, field.w, 2}, Palette::error);
        Box popup{left, top, width, height};
        ui.fill(popup, Palette::surface);
        ui.outline(popup, Palette::error);
        for (int i = 0; i < count; ++i)
            ui.text({left+9, top+5+i*19, width-18, 19}, lines[i], Palette::error);
        ui.text({left+9, top+height-24, width-18, 20}, "Enter  Apply    Esc  Revert", Palette::secondary);
    }
};
}
