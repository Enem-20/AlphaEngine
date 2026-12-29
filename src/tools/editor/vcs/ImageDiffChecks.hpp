#pragma once
#include "ImageDiff.hpp"
#include <Alpha/Engine/Authoring/ImageDecode.hpp>
#include <Alpha/Engine/GameFrame.hpp>

namespace Editor::Vcs {
inline Status checkImageDiff() {
    // A 32-bit two-pixel BMP with a transparent red texel next to an opaque one.
    auto bitmap = [](int w, int h) {
        std::string bytes(54 + 4 * w * h, '\0');
        bytes[0] = 'B';
        bytes[1] = 'M';
        bytes[2] = char(bytes.size());
        bytes[10] = 54;
        bytes[14] = 40;
        bytes[18] = char(w);
        bytes[22] = char(h);
        bytes[26] = 1;
        bytes[28] = 32;
        bytes[56] = char(255);
        bytes[61] = char(255);
        return bytes;
    };
    auto a = bitmap(2, 1), b = a;
    ImageDiff comparison;
    if (!ImageDiff::supports("picture.Jpeg") || ImageDiff::supports("bad.png.url") ||
        comparison.load("image.bmp", {}, {}) || comparison.load("bad.bmp", a.substr(0, 59), {}) ||
        Authoring::decodeImage(a, 7))
        return fail("Image comparison validation");
    if (!comparison.load("image.bmp", a, a) || comparison.stats().changed || !comparison.load("image.bmp", a, {}) ||
        comparison.stats().removed != 2 || !comparison.load("image.bmp", {}, a) || comparison.stats().added != 2)
        return fail("Image comparison did not handle unchanged or absent revisions");
    if (!comparison.load("image.bmp", a, bitmap(1, 2)) || comparison.stats().total != 3)
        return fail("Image comparison counted pixels outside both revisions");
    b[56] = char(127);
    if (!comparison.load("image.bmp", a, b) || comparison.stats().modified() != 1)
        return fail("Hidden RGB difference missed");
    b = a;
    b[57] = char(255);
    if (!comparison.load("image.bmp", b, a) || comparison.stats().removed != 1 || comparison.stats().added ||
        comparison.stats().modified())
        return fail("Disappearing texel not classified as removed");
    if (auto s = comparison.load("image.bmp", a, b); !s) return s;
    if (comparison.stats().removed || comparison.stats().added != 1 || comparison.stats().modified())
        return fail("Visible texel not classified as added");
    if (comparison.load("bad.png", a, "junk") || comparison.stats().changed != 1 || comparison.stats().width != 2 ||
        comparison.stats().height != 1)
        return fail("Alpha difference lost on invalid reload");

    auto runtime = Runtime::create(Config{.workers = 1, .headless = true});
    if (!runtime) return fail(runtime.error());
    Surface ui(*runtime);
    auto& frame = runtime->draw();
    auto draw = [&](int x = 0, int y = 0, float wheel = 0.f) -> Status {
        ui.begin(nullptr);
        ui.mouse = {.x = float(x), .y = float(y), .pressed = x != 0 && !wheel, .inside = true};
        ui.gestures.wheel = wheel;
        ui.gestures.wheelX = float(x);
        ui.gestures.wheelY = float(y);
        frame.begin();
        comparison.draw(ui, frame, {0, 0, 800, 400});
        if (!frame.frame().count || !frame.frame().atlas.rgba) return fail("Missing comparison image");
        return ui.finish();
    };
    auto red = [&](unsigned x) {
        const auto tex = frame.frame().atlas;
        return tex.rgba[4 * (tex.width * (tex.height / 2) + x)];
    };
    if (auto s = draw(); !s) return s;
    const auto original = frame.frame().atlas;
    if (red(180) == red(580) || red(580) != 255 || red(180) == red(190) || !draw() ||
        frame.frame().atlas.revision != original.revision)
        return fail("Split comparison, transparency or idle frame reuse failed");
    auto border = red(536);
    if (!draw(275, 13) || red(536) == border || !draw(275, 13) || red(536) != border)
        return fail("Split image changes cannot be toggled");
    if (!draw(77, 13) || red(380) <= 186 || red(380) >= 255) return fail("Image overlay blend failed");
    if (!draw(137, 13) || red(380) == 255 || !draw(180, 185) || red(380) != 255)
        return fail("Image wipe direction failed");
    if (!draw(200, 13) || red(380) != (ui.color(Palette::success) >> 16) || red(430) > 100)
        return fail("Image heatmap did not distinguish transparency changes");
    auto id = frame.frame().atlas.revision;
    if (!draw(380, 210, 1) || frame.frame().atlas.revision == id)
        return fail("Image zoom did not refresh the comparison");
    if (!comparison.load("image.bmp", b, a) || !draw(200, 13) || red(380) != (ui.color(Palette::error) >> 16))
        return fail("Image heatmap did not identify removed pixels");
    ui.projectColors[Palette::error] = 0x387ab1;
    if (!draw() || red(380) != 0x38)
        return fail("Image heatmap did not refresh the removed color after a theme change");
    if (!comparison.load("image.bmp", a, a) || !draw()) return fail("Identical image comparison failed");
    return {};
}
} // namespace Editor::Vcs
