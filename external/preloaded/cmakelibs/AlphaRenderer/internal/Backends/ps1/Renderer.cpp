#include "Hardware.hpp"
#include <bit>
#include <cstddef>
#include <psxetc.h>
#include <psxgpu.h>

namespace Alpha::Engine::Render {
namespace {
constexpr int width = 320, height = 240;
constexpr unsigned pages = 4;
constexpr int pageX(unsigned i) { return width + (i & 1) * 256; }
constexpr int pageY(unsigned i) { return (i >> 1) * 256; }
static_assert(width % 64 == 0 && height * 2 <= 512);
static_assert(pageX(pages - 1) + 256 <= 1024 && pageY(pages - 1) + 256 <= 512);
constexpr unsigned maxPrimitives = ALPHA_PS1_PRIMITIVES;
TexturePage cached[pages];
struct Blit {
    std::uint32_t tag;
    DR_TPAGE_T page;
    SPRT_T sprite;
};
union Packet { TILE tile; Blit blit; POLY_FT4 sprite; POLY_FT3 textured; POLY_F4 solid; POLY_F3 triangle; };
struct Frame {
    DISPENV display;
    DRAWENV draw;
    DR_TPAGE_T modes[pages];
    std::uint32_t head;
    Packet packets[maxPrimitives];
};

Frame frames[2];
Frame* current = frames;
Packet* cursor;
Packet* limit;
void* tail;

void begin() {
    cursor = current->packets;
    limit = cursor + maxPrimitives;
    current->head = 0x00ffffff;
    tail = &current->head;
}

void append(void* item) {
    catPrim(tail, item);
    tail = item;
    ++cursor;
}

bool transfer(unsigned page, const std::uint16_t* pixels, unsigned y, unsigned w, unsigned h) {
    RECT target;
    setRECT(&target, pageX(page), pageY(page) + y, w, h);
    if (LoadImage(&target, reinterpret_cast<const std::uint32_t*>(pixels)) < 0) return false;
    DrawSync(0);
    return true;
}
}

void initializeVideo() {
    ResetGraph(0);
    SetVideoMode(MODE_NTSC);
    for (unsigned i = 0; i < 2; ++i) {
        auto& frame = frames[i];
        SetDefDispEnv(&frame.display, 0, i * height, width, height);
        SetDefDrawEnv(&frame.draw, 0, i * height, width, height);
        frame.draw.tpage = getTPage(2, 1, pageX(0), pageY(0));
        frame.draw.isbg = 1;
        setRGB0(&frame.draw, 0, 0, 0);
        for (unsigned page = 0; page < pages; ++page)
            setDrawTPage_T(&frame.modes[page], frame.draw.dfe, frame.draw.dtd, getTPage(2, 1, pageX(page), pageY(page)));
    }
    current = frames;
    for (auto& page : cached) page = {};
    begin();
    SetDispMask(1);
}

[[gnu::noinline]] static bool uploadRows(unsigned page, const TexturePage& atlas, unsigned stride) {
    constexpr unsigned capacity = 256 * 4;
    alignas(4) std::uint16_t rows[capacity];
    if (stride != atlas.width) std::memset(rows, 0, sizeof(rows));
    const unsigned batch = capacity / stride;
    for (unsigned y = 0; y < atlas.height; y += batch) {
        const unsigned count = atlas.height - y < batch ? atlas.height - y : batch;
        for (unsigned i = 0; i < count; ++i) atlas.copyRow(y + i, rows + i * stride);
        if (!transfer(page, rows, y, stride, count)) return false;
    }
    return true;
}

static bool uploadTexture(unsigned page, const TexturePage& atlas) {
    if (!atlas.valid()) return false;
    const auto w = atlas.width, h = atlas.height;
    constexpr unsigned dmaPixels = 32 / sizeof(std::uint16_t);
    if (atlas.pixels && w * h % dmaPixels == 0 && (reinterpret_cast<std::uintptr_t>(atlas.pixels) & 3) == 0)
        return transfer(page, atlas.pixels, 0, w, h);

    const unsigned stride = (w + dmaPixels - 1) / dmaPixels * dmaPixels;
    return uploadRows(page, atlas, stride);
}

static bool fillTile(int x, int y, int w, int h, unsigned rgb, bool additive) {
    if (w <= 0 || h <= 0) return false;
    if (x >= width || y >= height || x <= -w || y <= -h) return true;
    if (cursor == limit) return false;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    auto* tile = &cursor->tile;
    setTile(tile);
    setSemiTrans(tile, additive);
    setXY0(tile, x, y);
    setWH(tile, w > width - x ? width - x : w, h > height - y ? height - y : h);
    setRGB0(tile, rgb >> 16, rgb >> 8, rgb);
    append(tile);
    return true;
}

bool fill(int x, int y, int w, int h, unsigned rgb) {
    return fillTile(x, y, w, h, rgb, false);
}

static bool blitSprite(const DrawCommand& item) {
    if (cursor == limit) return false;
    const auto* p = item.points;
    const unsigned page = item.surface.page;
    if (item.u + item.w > cached[page].width || item.v + item.h > cached[page].height) return false;
    const bool additive = item.surface.blend == 1;
    const unsigned color = ((item.color >> 1) & 0x7f7f7f) + (item.color & 0x010101);
    const unsigned red = color >> 16, green = color >> 8, blue = color;
    auto* blit = &cursor->blit;
    setlen(blit, sizeof(Blit) / sizeof(std::uint32_t) - 1);
    blit->page = current->modes[page];
    auto* q = &blit->sprite;
    setSprt_T(q);
    setSemiTrans_T(q, additive);
    setUV0(q, item.u, item.v);
    setXY0(q, p[0].x, p[0].y);
    setWH(q, item.w, item.h);
    setRGB0(q, red, green, blue);
    append(blit);
    return true;
}

static bool record(const DrawCommand& item) {
    const auto* p = item.points;
    const auto color = item.color;
    const bool additive = item.surface.blend == 1;
    if (item.textured() && item.mapping.mapped) {
        if (cursor == limit) return false;
        const unsigned page = item.surface.page;
        const unsigned right = item.u + item.w, bottom = item.v + item.h;
        if (!item.h || right > cached[page].width || bottom > cached[page].height) return false;
        auto* q = &cursor->textured;
        const auto& uv = item.mapping.corners;
        static_assert(sizeof(DrawCommand::Point) == 4 && sizeof(POLY_FT3) == 32);
        const auto xy0 = std::bit_cast<unsigned>(p[0]);
        const auto xy1 = std::bit_cast<unsigned>(p[1]);
        const auto xy2 = std::bit_cast<unsigned>(p[2]);
        auto biased = [](unsigned xy) { return (xy ^ 0x80008000u) - 0x7c007c00u; };
        if ((biased(xy0) | biased(xy1) | biased(xy2)) & 0xf800f800u) return false;
        auto validUV = [&](auto corner) {
            return unsigned(corner.u - item.u) <= item.w && unsigned(corner.v - item.v) <= item.h;
        };
        if (!validUV(uv[0]) || !validUV(uv[1]) || !validUV(uv[2])) return false;
        setPolyFT3(q);
        setSemiTrans(q, additive);
        setTPage(q, 2, 1, pageX(page), pageY(page));
        setXY3(q, p[0].x, p[0].y, p[1].x, p[1].y, p[2].x, p[2].y);
        setUV3(q, uv[0].u,uv[0].v, uv[1].u,uv[1].v, uv[2].u,uv[2].v);
        setRGB0(q, (((color >> 16) & 255) + 1) / 2, (((color >> 8) & 255) + 1) / 2, ((color & 255) + 1) / 2);
        append(q);
        return true;
    }
    if (!item.textured() && p[2].x == p[3].x && p[2].y == p[3].y) {
        const auto valid = [](DrawCommand::Point point) {
            return (unsigned(point.x + 1024) | unsigned(point.y + 1024)) < 2048;
        };
        if (!valid(p[1]) || !valid(p[2])) return false;
        if (unsigned(p[0].x) >= width || unsigned(p[0].y) >= height) {
            if (!valid(p[0])) return false;
            if ((p[0].x < 0 && p[1].x < 0 && p[2].x < 0) ||
                (p[0].x >= width && p[1].x >= width && p[2].x >= width) ||
                (p[0].y < 0 && p[1].y < 0 && p[2].y < 0) ||
                (p[0].y >= height && p[1].y >= height && p[2].y >= height)) return true;
        }
        if (cursor == limit) return false;
        auto* q = &cursor->triangle;
        setPolyF3(q);
        setSemiTrans(q, additive);
        static_assert(sizeof(DrawCommand::Point) == 4 && sizeof(POLY_F3) == 20);
        static_assert(offsetof(POLY_F3, x0) == 8 && offsetof(POLY_F3, y2) == 18);
        setXY3(q, p[0].x, p[0].y, p[1].x, p[1].y, p[2].x, p[2].y);
        setRGB0(q, color >> 16, color >> 8, color);
        append(q);
        return true;
    }
    auto point = [&](int i) { return std::bit_cast<unsigned>(p[i]); };
    auto biased = [](unsigned xy) { return (xy ^ 0x80008000u) - 0x7c007c00u; };
    const bool aligned = p[0].x == p[3].x && p[1].x == p[2].x && p[0].y == p[1].y && p[2].y == p[3].y;
    const auto w = p[2].x - p[0].x, h = p[2].y - p[0].y;
    if (!item.textured() && aligned && w > 0 && h > 0)
        return fillTile(p[0].x, p[0].y, w, h, color, additive);
    if (aligned && item.textured() && w == item.w && h == item.h && h > 0) {
        if ((biased(point(0)) | biased(point(2))) & 0xf800f800u) return false;
        return blitSprite(item);
    }
    if ((biased(point(0)) | biased(point(1)) | biased(point(2)) | biased(point(3))) & 0xf800f800u)
        return false;
    if (!item.textured() && ((p[0].x < 0 && p[1].x < 0 && p[2].x < 0 && p[3].x < 0) ||
        (p[0].x >= width && p[1].x >= width && p[2].x >= width && p[3].x >= width) ||
        (p[0].y < 0 && p[1].y < 0 && p[2].y < 0 && p[3].y < 0) ||
        (p[0].y >= height && p[1].y >= height && p[2].y >= height && p[3].y >= height))) return true;
    if (cursor == limit) return false;
    auto& packet = *cursor;
    auto position = [&](auto* q) {
        setXY4(q, p[0].x, p[0].y, p[1].x, p[1].y, p[3].x, p[3].y, p[2].x, p[2].y);
        append(q);
    };
    if (item.textured()) {
        const unsigned page = item.surface.page;
        const unsigned right = item.u + item.w, bottom = item.v + item.h;
        if (!item.h || right > cached[page].width || bottom > cached[page].height) return false;
        const auto red = (((color >> 16) & 255) + 1) / 2;
        const auto green = (((color >> 8) & 255) + 1) / 2;
        const auto blue = ((color & 255) + 1) / 2;
        auto* q = &packet.sprite;
        setPolyFT4(q);
        setSemiTrans(q, additive);
        setUVWH(q, item.u, item.v, item.w - (right == 256), item.h - (bottom == 256));
        setTPage(q, 2, 1, pageX(page), pageY(page));
        setRGB0(q, red, green, blue);
        position(q);
    } else {
        auto* q = &packet.solid;
        setPolyF4(q);
        setSemiTrans(q, additive);
        setRGB0(q, color >> 16, color >> 8, color);
        position(q);
    }
    return true;
}

static bool record(const DrawCommand& original, Camera2D camera) {

    auto item = original;
    auto transform = [&](short p, float origin) -> short {
        const float mapped = (p - origin) * camera.zoom;
        if (mapped < -1024) return -1024;
        if (mapped > 1023) return 1023;
        return static_cast<short>(mapped < 0 ? mapped - .5f : mapped + .5f);
    };
    for (auto& p : item.points) {
        p.x = transform(p.x, camera.x);
        p.y = transform(p.y, camera.y);
    }
    return record(item);
}

Status present(const RenderFrame& frame, unsigned interval, Camera2D camera) {
    if (frame.count && !frame.commands) return fail("Missing draw commands");
    const auto& order = frame.order;
    if (!order.valid(frame.count)) return fail("Invalid draw order");
    begin();
    const bool identity = camera == Camera2D{};
    unsigned bound{};
    struct Range { unsigned first, last; };
    const Range ranges[]{{0, order.canvas}, {order.scene, order.end},
                         {order.canvas, order.scene}, {order.end, frame.count}};
    for (auto [first, last] : ranges) {
        for (unsigned i = first; i < last; ++i) {
            const auto& command = frame.commands[i];
            if (command.textured()) {
                const unsigned page = command.surface.page;
                if (page >= pages) return fail("PS1 texture page out of range");
                if (!(bound & (1u << page))) {
                    const auto* texture = frame.texture(page);
                    if (!texture || !texture->valid()) return fail("Missing texture page");
                    auto& old = cached[page];
                    if (*texture != old) {
                        old = {};
                        if (!uploadTexture(page, *texture)) return fail("Cannot upload texture page");
                        old = *texture;
                    }
                    bound |= 1u << page;
                }
            }
            if (!(identity ? record(command) : record(command, camera))) return fail("Invalid draw command or GPU queue overflow");
        }
    }
    termPrim(tail);
    DrawSync(0);
    if (interval) VSync(interval > 1 ? static_cast<int>(interval) : 0);
    auto* next = current == frames ? frames + 1 : frames;
    PutDispEnv(&next->display);
    if (DrawOTagEnv(&current->head, &current->draw) < 0) return fail("Cannot submit GPU commands");
    current = next;
    return {};
}
}
