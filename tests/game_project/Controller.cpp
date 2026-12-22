#include <Alpha/Engine/GameLoop.hpp>
#include <components/Health.hpp>
using namespace Alpha::Engine;

int main(int argc, char** argv) {
    return Game::launch(argc, argv, "TestGame", [](Runtime& game, const Game::Launch&) -> Status {
        auto hero = game.createObject("Hero");
        if (!hero) return fail(hero.error());
        auto controller = (*hero)->addBehaviour("Lua", "Controller.lua");
        if (!controller) return fail(controller.error());
        if (auto result = game.tick(.01f); !result) return result;
        auto* hp = (*hero)->getComponent<Health>();
        if (!hp || hp->current != 76) return fail("Lua component was not bound");
        return {};
    });
}
