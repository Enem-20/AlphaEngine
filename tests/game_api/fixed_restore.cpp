#include "../Check.hpp"
#include <Alpha/Engine/Game.hpp>
#if !ALPHA_PS1
#include <thread>
#endif

using namespace Alpha::Engine;

namespace {

struct SparseState {
    unsigned value{};
};

void restoreSparseComponents(Runtime& game) {
    auto* first = MUST(game.createObject("First saved component"));
    const auto firstId = first->id();
    MUST(first->addComponent(SparseState{17}));
    for (unsigned i = 0; i < 35; ++i) MUST(game.createObject("Gap"));
    auto* last = MUST(game.createObject("Last saved component"));
    const auto lastId = last->id();
    MUST(last->addComponent(SparseState{53}));
    const auto before = MUST(game.serializeGame());
    MUST(first->removeComponent<SparseState>());
    MUST(game.destroyObject(lastId));
    MUST(game.deserializeGame(before));
    CHECK(MUST(game.serializeGame()) == before);
    CHECK(game.findObject(firstId)->getComponent<SparseState>()->value == 17);
    CHECK(game.findObject(lastId)->getComponent<SparseState>()->value == 53);
}

}

int Alpha::Engine::runGame(Runtime& game) {
    static_assert(!GameLimits::dynamic);
#if !ALPHA_PS1
    std::thread worker([&] { CHECK_ERROR(game.membershipRevision()); });
    worker.join();
#endif
    CHECK(MUST(game.membershipRevision()) == 0);
    auto* incoming = MUST(game.createObject("Incoming"));
    const auto incomingId = incoming->id();
    MUST(incoming->addBehaviour("Lua", "rejectRestore.lua"));
    incoming->transform().position.x = 7;
    auto rejected = MUST(game.serializeGame());
    decltype(incoming->id()) padding[8]{};
    for (auto& id : padding)
        id = MUST(game.createObject("Incoming padding"))->id();
    auto larger = MUST(game.serializeGame());
    for (auto id : padding) MUST(game.destroyObject(id));
    MUST(game.destroyObject(incomingId));

    auto* previous = MUST(game.createObject("Previous"));
    const auto previousId = previous->id();
    MUST(previous->addBehaviour("Lua", "probe.lua"));
    const auto retainedId = MUST(game.createObject("Retained padding"))->id();
    MUST(game.tick(.01f));
    MUST(game.tick(.01f));
    CHECK(previous->transform().position.z == 2);
    auto before = MUST(game.serializeGame());
    CHECK(rejected.size() < before.size() && before.size() < larger.size());
    auto revision = MUST(game.sceneRevision());
    CHECK_ERROR(game.deserializeGame(rejected.substr(0, rejected.size() - 1)));
    CHECK(MUST(game.sceneRevision()) == revision);
    CHECK(MUST(game.serializeGame()) == before);

    for (const auto* invalid : {&rejected, &larger}) {
        auto attempt = MUST(game.sceneRevision());
        CHECK_ERROR(game.deserializeGame(*invalid));
        CHECK(MUST(game.sceneRevision()) != attempt);
        CHECK(!game.findObject(incomingId) && game.findObject(previousId) && game.findObject(retainedId));
        CHECK(MUST(game.serializeGame()) == before);
    }
    MUST(game.tick(.01f));
    CHECK(game.findObject(previousId)->transform().position.z == 3);

    previous = game.findObject(previousId);
    MUST(previous->addBehaviour("Lua", "rejectRestore.lua"));
    previous->transform().position.x = 7;
    CHECK_ERROR(game.deserializeGame(rejected));
    unsigned live = 0;
    game.each<Transform>([&](Transform&) { ++live; });
    CHECK(live == 0 && !game.findObject(incomingId) && !game.findObject(previousId));
    restoreSparseComponents(game);
    MUST(game.createObject("Recovered"));
    MUST(game.tick(.01f));
    return 0;
}
