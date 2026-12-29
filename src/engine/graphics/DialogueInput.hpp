#pragma once

#include <Alpha/Engine/GameInput.hpp>

namespace Alpha::Engine::UI {
struct DialogueInput {
    bool use{}, cancel{}, language{}, up{}, down{}, click{}, hover{}, downMouse{}, release{};
    int number{-1};
    float x{}, y{};
    bool enter{}, confirm{}, inspect{}, remove{}, primary{};

    PointerInput pointer() const { return {x, y, hover, click}; }

    void mergeInput(const DialogueInput& next) {
        use |= next.use;
        cancel |= next.cancel;
        language |= next.language;
        up |= next.up;
        down |= next.down;
        enter |= next.enter;
        confirm |= next.confirm;
        inspect |= next.inspect;
        remove |= next.remove;
        primary |= next.primary;
        if (next.number >= 0) number = next.number;
        if (!click || next.click) { x = next.x; y = next.y; hover = next.hover; }
        click |= next.click;
        release |= next.release;
        downMouse = next.downMouse;
    }
    void consumeEdges() {
        *this = {.hover = hover, .downMouse = downMouse, .x = x, .y = y};
    }

    void applyPad(GameInput pad) {
        up |= pad.down(GameButton::Up);
        down |= pad.down(GameButton::Down);
        primary |= pad.down(GameButton::Cross);
        confirm |= primary;
        enter |= pad.down(GameButton::Triangle);
        inspect |= pad.down(GameButton::R1);
        remove |= pad.down(GameButton::Square);
        cancel |= pad.down(GameButton::Circle);
        language |= pad.down(GameButton::L1);
        use |= enter || confirm;
    }

    static DialogueInput fromPad(GameInput pad) {
        DialogueInput c;
        c.applyPad(pad);
        return c;
    }
    static DialogueInput read(auto& runtime) {
#if ALPHA_PS1
        return fromPad(runtime.input());
#else
        auto w = runtime.windows().main();
        return w ? keyboard(*w) : DialogueInput{};
#endif
    }

    static DialogueInput keyboard(auto& window) {
        DialogueInput c;
        auto press = [&](int key) { return window.isKeyPressed(key); };
        c.up = press(82) || press(26);
        c.down = press(81) || press(22);
        c.enter = press(8);
        c.confirm = press(40) || press(44);
        c.primary = c.confirm;
        c.inspect = press(9);
        c.remove = press(27);
        c.use = c.enter || c.confirm;
        c.cancel = press(41) || press(42);
        c.language = press(43) || press(15);
        for (int i = 0; i < 9; ++i)
            if (press(30 + i))
                c.number = i;
        if (auto mouse = window.pointer()) {
            c.click = mouse->pressed && mouse->inside;
            c.downMouse = mouse->down;
            c.release = mouse->released;
            c.x = mouse->x;
            c.y = mouse->y;
            c.hover = mouse->inside;
        }
        return c;
    }
};

}
