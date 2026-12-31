#pragma once

#include <concepts>

namespace Alpha::Engine::Win98 {

enum class Mode { play, selfTest, smoke };
enum Key : unsigned { left = 1, right = 2, up = 4, down = 8, space = 16 };

class Canvas {
public:
    static constexpr int width = 320, height = 200;
    void fill(int x, int y, int w, int h, unsigned color) noexcept;
    const unsigned char* pixels() const noexcept { return pixels_; }
private:
    unsigned char pixels_[width * height]{};
};

namespace detail {
using Frame = void (*)(void*, Canvas&, unsigned);
int run(const char* title, void* state, Frame frame, unsigned limit) noexcept;
}

template<class F>
concept FrameHandler = requires(F& frame, Canvas& canvas, unsigned keys) {
    { frame(canvas, keys) } -> std::same_as<void>;
};

template<FrameHandler F>
int run(const char* title, F frame, unsigned limit = 0) noexcept {
    return detail::run(title, &frame, [](void* state, Canvas& canvas, unsigned keys) {
        (*static_cast<F*>(state))(canvas, keys);
    }, limit);
}

// Supplied by the game when using alpha_add_win98_game.
int application(Mode mode) noexcept;
}
