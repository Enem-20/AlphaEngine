#include "Check.hpp"
#include "../src/modules/ui/Interaction.hpp"

int main() {
    namespace ui = Alpha::Engine::UI;
    namespace controls = ui::interaction;
    ui::Button a{}, b{};
    controls::Node first{.id = 1, .button = &a};
    controls::Node second{.id = 2, .button = &b};
    controls::Input input{};
    input.controls = {&first, &second};
    input.focused = true;
    input.keys.next = true;
    controls::interact(input);
    CHECK(a.focused && !b.focused);
    input.keys.activate = true;
    controls::interact(input);
    CHECK(!a.focused && b.focused && b.clicked);
    input.keys = {};
    input.capture = second.id;
    input.mouse.down = true;
    input.controls.pop_back();
    controls::interact(input);
    CHECK(!input.focus && !input.capture);
    input.keys.previous = true;
    controls::interact(input);
    CHECK(a.focused);
}
