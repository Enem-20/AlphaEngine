#include "../Check.hpp"
#include <Scenes.hpp>

using namespace Alpha::Engine;
static_assert(GameLimits::worldSlots == 9 && GameLimits::worldReads == 3);

int main(int, char** argv) {
    auto game = MUST(Runtime::create({.workers=1, .silent=true, .headless=true}, argv[0]));
    Gameplay::Scenes scenes;
    auto update = [&] {
        MUST(scenes.world.update(game, scenes, Gameplay::Worlds::catalog));
        MUST(scenes.update(game, .01f));
    };
    MUST(scenes.start(game));
    update();
    CHECK(game.ui().size() == 2 && game.ui().widget("port") && game.ui().widget("info"));
    scenes.bySourceId(game, 8)->transform().position.x = 13;
    scenes.sync(game);
    auto* traveller = MUST(scenes.spawn(game, "Companion"));
    traveller->transform().position.y = 26;
    auto port = MUST(game.serializeGame());
    MUST(scenes.load(game, "Hill"));
    update();
    auto hill = MUST(game.serializeGame());
    auto* tower = scenes.bySourceId(game, 12);
    auto* title = game.ui().widget("hill", "title");
    CHECK(title && tower && !game.ui().widget("port"));
    const auto revision = scenes.revision();
    auto* sources = Gameplay::Layout::screenSources;
    // The staged and active screens deliberately publish the same name.
    sources[0].source = R"({"type":"Canvas","screen":"hill"})";
    const auto* info = std::exchange(sources[1].source, R"({"type":"InvalidWidget"})");
    CHECK_ERROR(game.deserializeGame(port));
    CHECK(scenes.index() == 1 && scenes.revision() == revision && scenes.bySourceId(game,12) == tower);
    CHECK(game.ui().size() == 2 && game.ui().widget("hill", "title") == title);
    sources[1].source = info;
    for (unsigned i = 0; i < 3; ++i) {
        MUST(game.deserializeGame(port));
        update();
        CHECK(scenes.index() == 0 && scenes.objectCount() == 3 && scenes.parent(1) == 0);
        CHECK(scenes.bySourceId(game, 8)->transform().position.x == 13);
        CHECK(scenes.bySourceId(game, 10)->transform().position.x == 13);
        CHECK(scenes.object(game, 2)->transform().position.y == 26);
        CHECK(game.ui().size() == 2 && game.ui().widget("info") && !game.ui().widget("hill", "title"));
        MUST(game.deserializeGame(hill));
        update();
        CHECK(scenes.index() == 1 && scenes.objectCount() == 1 && scenes.bySourceId(game, 12));
        CHECK(game.ui().size() == 2 && game.ui().widget("hill", "title") && !game.ui().widget("info"));
    }
}
