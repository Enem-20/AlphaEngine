#include "FixedRaster.hpp"
#include <array>
#include <cassert>
#include <cstdio>

using namespace Alpha::Engine;

constexpr int width = 320, height = 240, stride = 327;
using Pixel = std::uint32_t;
static Pixel pixels[stride * height + 1];
static Android::FixedRaster renderer;
static unsigned reads;
static void custom(const void* source, unsigned y, std::uint16_t* row) noexcept {
    ++reads;
    std::memcpy(row, static_cast<const std::uint16_t*>(source) + y * 2, 4);
}

int main() {
    DrawCommand items[5]{};
    RenderFrame frame{{}, items, 1};
    auto run = [&] { return renderer.render(frame, pixels, width, height, stride); };
    std::fill_n(pixels, std::size(pixels), 0xaaaaaaaa);
    items[0] = {{{-2,-1}, {321,-1}, {321,240}, {-2,240}}, 0x123456};
    assert(run());
    for (int i = 0; i < stride * height; ++i)
        assert(pixels[i] == (i % stride < width ? 0xff563412u : 0xaaaaaaaau));
    constexpr auto background = 0xff563412u;
    constexpr auto red = 0xff0000ffu, blue = 0xffff0000u, green = 0xff00ff00u;
    std::uint16_t tex[]{pixel(0xff0000), pixel(0x00ff00), 0, pixel(0x0000ff)};
    frame.atlas = {nullptr, 2, 2, 1, nullptr, nullptr, tex, custom};
    items[1] = {{{-1,-1}, {3,-1}, {3,3}, {-1,3}}, 0xffffff, 0,0,2,2};
    frame.count = 2;
    assert(run() && reads == 2);
    assert(pixels[0] == red && pixels[1] == green && pixels[2] == green && pixels[3] == background);
    assert(pixels[stride] == background && pixels[stride+1] == blue);
    items[1].points[0] = {2,2}; items[1].points[1] = {0,2};
    items[1].points[2] = {0,0}; items[1].points[3] = {2,0};
    assert(run() && reads == 2);
    assert(pixels[0] == blue && pixels[1] == background);
    assert(pixels[stride] == green && pixels[stride+1] == red);
    tex[2] = pixel(0);
    ++frame.atlas.revision;
    assert(run() && reads == 4 && pixels[1] == 0xff000000u);
    std::uint8_t mask[]{2,1};
    TexturePage font{nullptr,2,2,1,nullptr,mask};
    frame.pages = &font;
    frame.pageCount = 1;
    items[1].surface = {1, 1};
    items[1].color = 0x808080;
    assert(run());
    assert(pixels[0] == background && pixels[1] == 0xffd5b391u && pixels[stride] == 0xffd5b391u);
    items[1].color = 0xffffff;
    assert(run() && pixels[1] == 0xffffffffu);
    frame.order = {0,1,2};
    assert(run() && pixels[1] == background);
    frame.order = {};
    // Two additive triangles touch at pixel centres along the shared diagonal.
    items[1] = {{{0,0},{8,0},{0,8},{0,8}},0x100302,0,0,0,0,{0,1}};
    items[2] = {{{8,8},{8,0},{0,8},{0,8}},0x100302,0,0,0,0,{0,1}};
    frame.count = 3;
    assert(run());
    for(int y=0;y<8;++y)
        for(int x=0;x<8;++x) assert(pixels[y*stride+x]==0xff583722u);
    items[1] = {{{0,0},{8,0},{0,8},{0,8}},0xffffff,0,0,2,2,{},{{{0,0},{2,0},{0,2}},true}};
    frame.count = 2;
    assert(run());
    assert(pixels[0]==red && pixels[5]==green && pixels[5*stride]==0xff000000u && pixels[7]==background);
    items[1].mapping.corners[0].u = 3;
    assert(!run());
    items[1] = {{{2,0},{6,0},{8,4},{4,4}},0xffffff,0,0,2,2};
    assert(run());
    assert(pixels[2]==red && pixels[5]==green && pixels[3*stride+6]==blue);
    // Invalid frames and unknown pages are rejected without accessing unbound data.
    items[1].u = 1; assert(!run()); items[1].u = 0;
    items[1].surface.page = 3; assert(!run());
    frame.order = {0,2,1}; assert(!run());
    frame = {{}, nullptr, 1}; assert(!run());
    frame = {{}, items, 1};
    assert(!renderer.render(frame, pixels, width, height, 319));
    assert(!renderer.render(frame, nullptr, width, height, stride));
    assert(!renderer.render(frame, pixels, 0, height, stride));
    assert(!renderer.render(frame, pixels, 8200, height, 8200));
    items[0] = {{{0,0},{160,0},{160,120},{0,120}},0x0000ff};
    assert(renderer.render(frame, pixels, 160, 120, stride));
    assert(pixels[79 + 59*stride] == blue && pixels[80 + 59*stride] == 0xff000000u);
    frame.atlas = {tex,2,2,1};
    items[0] = {{{-32768,-32768},{32767,-32768},{32767,32767},{-32768,32767}},0xffffff,0,0,2,2};
    assert(renderer.render(frame, pixels, 8192, 1, 8192));
    assert(renderer.render(frame, pixels, 1, 8192, 1));
    items[0].points[2].y = 32766;
    assert(renderer.render(frame, pixels, 8192, 1, 8192));
    assert(renderer.render(frame, pixels, 1, 8192, 1));
    assert(pixels[std::size(pixels)-1] == 0xaaaaaaaau);
    std::puts("Raster OK");
}
