#include <Alpha/Engine/MegaDrive.hpp>

namespace Alpha::Engine::MegaDrive {
namespace {
template<class T> inline volatile T& port(unsigned address) {
    return *reinterpret_cast<volatile T*>(address);
}
constexpr unsigned control = 0xc00004, data = 0xc00000;
constexpr unsigned plane = 0xc000, sprites = 0xf000;
inline void address(unsigned offset, unsigned command = 0x40000000u) {
    port<Row>(control) = command | ((offset & 0x3fff) << 16) | (offset >> 14);
}
inline void delay() { asm volatile("nop\n\tnop" ::: "memory"); }
}

void initialize() noexcept {
    const Word status = port<Word>(control);
    (void)status;
    // 320x224, plane A C000, window D000, B E000, sprites F000, scroll F800.
    static constexpr Byte regs[] = {4,4,0x30,0x34,7,0x78,0,0,0,0,0xff,0,0x81,0x3e,0,2,1,0,0};
    for (unsigned i = 0; i < sizeof regs; ++i) port<Word>(control) = 0x8000 | (i << 8) | regs[i];
    address(0);
    for (unsigned i = 0; i < 16384; ++i) port<Row>(data) = 0;
    address(0, 0xc0000000u);
    for (unsigned i = 0; i < 32; ++i) port<Row>(data) = 0;
    address(0, 0x40000010u);
    for (unsigned i = 0; i < 20; ++i) port<Row>(data) = 0;
    port<Byte>(0xa10009) = 0x40;
    port<Byte>(0xa1000b) = 0x40;
    port<Byte>(0xa10005) = 0x40;
    port<Byte>(0xa10003) = 0x40;
}

void display(bool enabled) noexcept { port<Word>(control) = enabled ? 0x8144 : 0x8104; }
void vblank() noexcept {
    while (port<Word>(control) & 8) {}
    while (!(port<Word>(control) & 8)) {}
}
bool pal() noexcept { return port<Byte>(0xa10001) & 0x40; }
Byte buttons() noexcept { return buttons(0); }
Byte buttons(unsigned player) noexcept {
    if (player > 1) return 0;
    auto& pad = port<Byte>(0xa10003 + 2 * player);
    const Byte high = pad;
    pad = 0;
    delay();
    const Byte low = pad;
    pad = 0x40;
    delay();
    return Byte(~((high & 0x3f) | ((low & 0x30) << 2)));
}
void color(unsigned index, Word bgr) noexcept {
    if (index >= 64) return;
    address(index * 2, 0xc0000000u);
    port<Word>(data) = bgr & 0xeee;
}
void tile(unsigned index, const Tile& pattern) noexcept {
    if (index >= plane / 32) return;
    address(index * 32);
    for (auto row : pattern.rows) port<Row>(data) = row;
}
void cell(unsigned x, unsigned y, Word attributes) noexcept {
    if (x >= columns || y >= rows) return;
    address(plane + (y * 64 + x) * 2);
    port<Word>(data) = attributes;
}
void sprite(unsigned slot, int x, int y, Word attributes, bool last) noexcept {
    if (slot >= 80) return;
    address(sprites + slot * 8);
    port<Word>(data) = (unsigned(y) + 128) & 0x3ff;
    port<Word>(data) = 0x500 | (last || slot == 79 ? 0 : slot + 1);
    port<Word>(data) = attributes;
    port<Word>(data) = (unsigned(x) + 128) & 0x1ff;
}
}
