#pragma once

namespace Editor::MonoFont {
// Native bitmap metrics. Every glyph occupies one editor cell.
inline constexpr char path[] = "ui/AlphaEditorTerminal.fnt";
inline constexpr int advance = 9;
inline constexpr int lineHeight = 18;
inline constexpr float size = 15.f;
constexpr float sizeFor(int width) { return width * size / advance; }

struct Strike {
    const char* font;
    float pixels;
};
// Hinted at the target size. Keep the logical column width independent
// of the nearest available bitmap, including at intermediate window sizes.
constexpr Strike compact(float cell) {
    if (cell < 7.5f) return {"ui/AlphaEditorTerminal11.fnt", 11.f};
    if (cell < 8.5f) return {"ui/AlphaEditorTerminal13.fnt", 13.f};
    return {path, size};
}
}
