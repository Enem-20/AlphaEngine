#pragma once

#include "TextInput.hpp"
#include "DiffView.hpp"
#include "DiffViewStyle.hpp"

namespace Editor::Vcs::revision_ui {
inline unsigned statusColor(std::string_view tag) {
    if (tag.contains("delete") || tag.contains('D')) return diff_style::ink(false);
    if (tag.contains("add") || tag.contains('A')) return diff_style::ink(true);
    return Palette::heading;
}
inline void sides(Surface& ui, Box box, const std::string& a, const std::string& b, std::string_view details) {
    const int side = std::min(186, box.w / 3);
    diff_style::heading(ui, {box.x, box.y, side - 4, box.h}, false, "A   " + a);
    diff_style::heading(ui, {box.x + side, box.y, side - 4, box.h}, true, "B   " + b);
    ui.text({box.x + 2 * side + 6, box.y, box.w - 2 * side - 6, box.h}, details, Palette::text);
}
inline std::string shortId(const std::string& rev) {
    if (rev == "local-add") return "Local add";
    if (rev == "work") return "Working copy";
    if (rev == "head") return "Head";
    if (rev == "have") return "Have";
    if (rev == "index") return "Index";
    return rev.substr(0, 12);
}
inline std::string tail(const std::string& path, int width) {
    size_t n = std::max(5, width / 8);
    if (path.size() <= n) return path;
    auto i = path.size() - n + 3;
    while (i < path.size() && (path[i] & 0xc0) == 0x80)
        ++i;
    return "..." + path.substr(i);
}
inline int scroll(Surface& ui, Box area, int& first, int rows, int height) {
    int visible = std::max(1, area.h / height);
    first = std::clamp(first + ui.scroll(area) * 3, 0, std::max(0, rows - visible));
    if (rows > visible) {
        Box track{area.x + area.w - 9, area.y, 8, area.h};
        int h = std::clamp(int(float(area.h) * visible / rows), 10, area.h);
        if (ui.hover(track) && (ui.gestures.held & LeftButton))
            first = std::clamp(int((ui.mouse.y - track.y - h * .5f) * (rows - visible) / std::max(1, area.h - h)), 0,
                               rows - visible);
        ui.fill(track, Palette::inset);
        ui.fill({track.x, track.y + int(float(first) * (area.h - h) / (rows - visible)), track.w, h}, Palette::muted);
    }
    return std::min(rows, first + visible);
}
inline void typeString(std::string& value, const std::vector<TextInput::Input>& events) {
    for (const auto& event : events) {
        if (event.key.scancode == Key::Backspace && !value.empty()) {
            size_t i = value.size() - 1;
            while (i && (value[i] & 0xc0) == 0x80)
                --i;
            value.resize(i);
        } else if (value.size() + event.text.size() < 512 && event.text.find_first_of("\r\n") == std::string::npos)
            value += event.text;
    }
}

} // namespace Editor::Vcs::revision_ui
