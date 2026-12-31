#include <Alpha/Engine/DOS.hpp>
#include "../Pentium/Game.hpp"

extern "C" int main() {
    namespace DOS = Alpha::Engine::DOS;
    DOS::Screen screen;
    Pentium::Game game;
    for (;;) {
        const unsigned key = DOS::readKey();
        if (key == DOS::Escape) return 0;
        Pentium::update(game, key);
        DOS::waitFrame();
        Pentium::draw(game, screen);
    }
}
