#pragma once

// The cartridge library is freestanding. No heap, ABI module, or hosted C++ runtime.
namespace Alpha::Engine::MegaDrive {
using Byte = unsigned char;
using Word = unsigned short;
using Row = unsigned int;
static_assert(sizeof(Word) == 2 && sizeof(Row) == 4);
enum Button : Byte { Up=1, Down=2, Left=4, Right=8, B=16, C=32, A=64, Start=128 };
struct Tile { Row rows[8]; };
constexpr unsigned columns = 40, rows = 28;
void initialize() noexcept;
void display(bool enabled) noexcept;
void vblank() noexcept;
Byte buttons() noexcept;
Byte buttons(unsigned player) noexcept;
bool pal() noexcept;
void color(unsigned index, Word bgr) noexcept;
void tile(unsigned index, const Tile& pattern) noexcept;
void cell(unsigned x, unsigned y, Word attributes) noexcept;
// Write a linked list of up to 80 sprites in consecutive slots. Each uses 2 x 2 tiles.
void sprite(unsigned slot, int x, int y, Word attributes, bool last) noexcept;
}
