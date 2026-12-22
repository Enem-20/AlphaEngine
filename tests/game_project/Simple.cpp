#include <Alpha/Engine/GameLoop.hpp>
using namespace Alpha::Engine;

Status start(Runtime& game) {
    auto hero = game.createObject("Hero");
    if (!hero) return fail(hero.error());
    return {};
}

int main(int argc, char** argv) {
    return Game::run(argc, argv, start);
}
