#undef NDEBUG
#include "Canvas.hpp"
#include <Alpha/Contracts/Material.hpp>
#include <Alpha/Engine/UI.hpp>
#if ALPHA_SOFTWARE_PREVIEW_LIGHT
#include <Alpha/Engine/GameMesh.hpp>
#endif
#include <array>
#include <cassert>
#include <limits>

using namespace Alpha::Engine;

#if ALPHA_SOFTWARE_PREVIEW_LIGHT
static void checkPreview() {
    GameMeshRenderer mesh;
    assert(mesh.begin(320, 240));
    constexpr ModelVertex vertices[]{
        {-1, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 1, 0}, {0, 1, 0, 0, 1, 0},
        {0, 0, 0, 0, 0, -1}, {1, 0, 0, 0, 0, -1}, {0, 1, 0, 0, 0, -1}};
    constexpr unsigned indices[]{0, 1, 2, 3, 4, 5};
    DrawCommand output[2]{};
    FrameEncoder encoder{output, 2};
    mesh.setSurface({}, {}, 0xff0000);
    assert(detail::drawLitMesh(mesh, {}, vertices, 6, indices, 6, 0xffffff, false, nullptr));
    assert(mesh.submit(encoder) && encoder.frame().count == 2);
    assert(output[0].color != output[1].color && output[0].color && output[1].color);
    assert(((output[0].color | output[1].color) & 0xffff) == 0);

    // Authored lighting takes precedence over the preview light.
    Lighting3D lights;
    const auto shade = lights.shade(1, {}, mesh.eye(), Surface3D{.emissive = 1});
    encoder.begin();
    assert(detail::drawLitMesh(mesh, {}, vertices, 6, indices, 6, 0xffffff, false, &shade));
    assert(mesh.submit(encoder) && encoder.frame().count == 2);
    assert(output[0].color == 0xff0000 && output[1].color == 0xff0000);
}
#endif

int main() {
#if ALPHA_SOFTWARE_PREVIEW_LIGHT
    checkPreview();
#endif
    Android::Canvas canvas;
    std::array<std::uint32_t, 24> output;
    output.fill(0xcafef00d);
    DrawCommand command{{{0,0}, {4,0}, {4,4}, {0,4}}, 0x123456};
    RenderFrame frame{{}, &command, 1};
    auto draw = [&](unsigned background = 0, Camera2D camera = {}) {
        return canvas.render(frame, output.data(), 4, 4, 6, camera, background);
    };
    assert(draw(0x010203, {2, 1, 1}));
    assert(output[0] == 0xff563412 && output[2] == 0xff030201 && output[18] == 0xff030201);
    for (unsigned y = 0; y < 4; ++y) assert(output[y*6+4] == 0xcafef00d && output[y*6+5] == 0xcafef00d);

    Material material;
    command.surface.material = &material;
    command.color = 0xff0000;
    material.a = .5f;
    assert(draw(0x0000ff) && output[0] == 0xff7f0080);
    material.blend = "additive";
    assert(draw(0x0000ff) && output[0] == 0xffff0080);
    material.blend = "opaque";
    assert(draw(0x0000ff) && output[0] == 0xff0000ff);
    material.blend = "premultiplied";
    assert(draw(0x0000ff) && output[0] == 0xff7f00ff);
    material.blend = "screen";
    assert(draw(0x0000ff) && output[0] == 0xffff00ff);

    // The CPU light map's alpha contains glare, so zero alpha must still darken the scene.
    std::uint8_t rgba[]{128, 64, 32, 0, 128, 64, 32, 0};
    TexturePage light{nullptr, 2, 1, 1, rgba};
    frame.pages = &light;
    frame.pageCount = 1;
    command.surface.page = 1;
    command.color = 0xffffff;
    command.w = 2;
    command.h = 1;
    material = {};
    material.blend = "multiply";
    material.filter = "linear";
    assert(draw(0x808080) && output[0] == 0xff102040);
    rgba[0] = 0;
    rgba[4] = 255;
    ++light.revision;
    assert(draw(0xffffff));
    assert((output[0] & 255) == 0 && (output[1] & 255) == 64);
    assert((output[2] & 255) == 191 && (output[3] & 255) == 255);

    // Compare the cached light-map rows with the direct sampler on a clipped target.
    std::array<std::uint32_t, 40 * 16> large{}, clipped{};
    const std::uint8_t gradient[]{0, 0, 0, 0, 255, 0, 0, 0, 0, 255, 0, 0, 255, 255, 0, 0};
    light = {nullptr, 2, 2, 2, gradient};
    command.h = 2;
    command.points[1] = {40, 0};
    command.points[2] = {40, 16};
    command.points[3] = {0, 16};
    assert(canvas.render(frame, large.data(), 40, 16, 40, {}, 0xffffff));
    assert(canvas.render(frame, clipped.data(), 24, 16, 40, {}, 0xffffff));
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 24; ++x) assert(large[y*40+x] == clipped[y*40+x]);
    assert(large.front() == 0xff000000 && large.back() == 0xff00ffff);

    const std::uint16_t pixels[]{pixel(0xff0000), pixel(0x00ff00), pixel(0x0000ff), 0};
    frame.atlas = {pixels, 2, 2, 1};
    command = {{{0,0}, {4,0}, {4,4}, {0,4}}, 0xffffff, 0, 0, 2, 2, {.material = &material}};
    material = {};
    material.offsetU = 1;
    material.scaleU = -1;
    assert(draw(0x010203));
    assert(output[0] == 0xff00ff00 && output[3] == 0xff0000ff);
    assert(output[18] == 0xff030201 && output[21] == 0xffff0000);

    material = {};
    command.layer = DrawCommand::Layer::Projected;
    command.points[2] = {0, 4};
    command.mapping = {{{0, 0}, {2, 0}, {0, 2}}, true};
    assert(draw(0x010203));
    assert(output[0] == 0xff0000ff && output[2] == 0xff00ff00);
    assert(output[12] == 0xffff0000 && output[21] == 0xff030201);
    std::swap(command.points[1], command.points[2]);
    std::swap(command.mapping.corners[1], command.mapping.corners[2]);
    assert(draw() && output[2] == 0xff00ff00 && output[12] == 0xffff0000);

    command = {{{2,-1}, {5,2}, {2,5}, {-1,2}}, 0xff0000, 0, 0, 0, 0, {.material = &material}};
    material.blend = "additive";
    material.a = .5f;
    assert(draw() && output[7] == 0xff000080 && output[8] == 0xff000080);
    command.layer = DrawCommand::Layer::Window;
    assert(!draw());
    UI::Canvas window{1};
    command.surface.components = {&window, [](const void* p, const char*) noexcept { return ComponentView{p}; }};
    assert(draw() && output[7] == 0xff000080);
    window.visible = false;
    assert(draw() && output[7] == 0xff000000);

    command.layer = DrawCommand::Layer::Default;
    material.blend = "unknown";
    assert(!draw());
    material = {};
    material.offsetU = std::numeric_limits<float>::infinity();
    assert(!draw());
    material = {};
    material.texture = "missing.png";
    assert(!draw());
    material = {};
    command.w = 3;
    command.h = 1;
    assert(!draw());
    frame.commands = nullptr;
    assert(!draw());
    frame.count = 0;
    assert(draw(0xabcd00) && output[0] == 0xff00cdab);
    assert(!canvas.render(frame, output.data(), 4, 4, 3));
    assert(!canvas.render(frame, nullptr, 4, 4, 4));
}
