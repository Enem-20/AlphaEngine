#pragma once

namespace Editor::MonoFont {
// Native bitmap metrics. Every glyph occupies one editor cell.
inline constexpr char path[] = "ui/AlphaEditorTerminal.fnt";
inline constexpr int advance = 9;
inline constexpr int lineHeight = 18;
inline constexpr float size = 15.f;
constexpr float sizeFor(int width) { return width * size / advance; }
}
