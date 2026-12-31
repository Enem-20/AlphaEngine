#pragma once

namespace Alpha::Engine::DOS {
enum Key : unsigned { Left = 1, Right = 2, Up = 4, Down = 8, Space = 16, Escape = 32 };

unsigned readKey() noexcept;
void waitFrame() noexcept;

class Screen {
public:
    static constexpr unsigned width = 320, height = 200;
    Screen() noexcept;
    ~Screen();
    Screen(const Screen&) = delete;
    Screen& operator=(const Screen&) = delete;

    void fill(unsigned x, unsigned y, unsigned w, unsigned h, unsigned char color) const noexcept;
};
}
