#include <Alpha/Engine/DOS.hpp>

namespace Alpha::Engine::DOS {
namespace {
void mode(unsigned short value) noexcept {
    asm volatile("int $0x10" : "+a"(value) :: "cc", "memory");
}

bool retrace() noexcept {
    unsigned char status;
    asm volatile("inb %%dx, %%al" : "=a"(status) : "d"(0x3da));
    return status & 8;
}
}

Screen::Screen() noexcept { mode(0x13); }
Screen::~Screen() { mode(3); }

unsigned readKey() noexcept {
    unsigned short code;
    asm volatile(
        "movb $1, %%ah\n\tint $0x16\n\tjz 1f\n\t"
        "xorb %%ah, %%ah\n\tint $0x16\n\tjmp 2f\n"
        "1: xorw %%ax, %%ax\n"
        "2:" : "=a"(code) :: "cc", "memory");
    switch (code >> 8) {
    case 0x4b: return Left;
    case 0x4d: return Right;
    case 0x48: return Up;
    case 0x50: return Down;
    case 0x39: return Space;
    case 0x01: return Escape;
    default: return 0;
    }
}

void waitFrame() noexcept {
    while (retrace()) {}
    while (!retrace()) {}
}

void Screen::fill(unsigned x, unsigned y, unsigned w, unsigned h, unsigned char color) const noexcept {
    if (x >= width || y >= height || !w || !h) return;
    if (w > width - x) w = width - x;
    if (h > height - y) h = height - y;
    unsigned offset = y * width + x;
    if (w == width) { w *= h; h = 1; }
    const unsigned pixel = color * 0x01010101u;
    while (h--) {
        auto dest = offset;
        auto words = w / 4;
        // ES normally addresses the COM data segment. Restore it before
        // the compiler emits any string operation on game memory.
        asm volatile(
            "pushw %%es\n\tmovw %w3, %%es\n\t"
            "addr32 rep stosl\n\tmovl %4, %%ecx\n\taddr32 rep stosb\n\tpopw %%es"
            : "+&D"(dest), "+&c"(words)
            : "a"(pixel), "r"(0xa000), "r"(w % 4)
            : "memory");
        offset += width;
    }
}
}
