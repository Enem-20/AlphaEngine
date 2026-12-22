#include "Check.hpp"
#include <Alpha/Contracts/Rectangle.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <thread>

using namespace Alpha::Engine;

void populate(GameObject&);
void checkPlayer(GameObject&);

static void checkIteration() {
    auto game = MUST(Runtime::create({.workers = 2, .headless = true}));
    auto saved = MUST(game.resources().emplace<int>("scope", 42));
    auto initial = MUST(game.serializeGame());
    CHECK_ERROR(game.endGameScope());
    for (int i = 0; i < 3; ++i) {
        MUST(game.beginGameScope());
        CHECK_ERROR(game.beginGameScope());
        auto scoped = game.resources();
        MUST(scoped.emplace<int>("scope", 13));
        auto* temporary = MUST(game.createObject("temporary"));
        MUST(temporary->addComponent(Rectangle{1, 2}));
        CHECK_ERROR(game.endGameScope());
        MUST(game.deserializeGame(initial));
        MUST(game.endGameScope());
        CHECK_ERROR(scoped.handle<int>("scope"));
        CHECK(*game.resources().get(saved) == 42);
    }
    auto* empty = MUST(game.createObject("empty"));
    auto* first = MUST(game.createObject("first"));
    auto* removed = MUST(game.createObject("removed"));
    auto* last = MUST(game.createObject("last"));
    CHECK(empty->getComponent<Transform>() == &empty->transform());
    CHECK_ERROR(empty->addComponent<Transform>());
    CHECK_ERROR(empty->removeComponent<Transform>());
    first->setActive(false);
    MUST(first->addComponent(Rectangle{1, 1}));
    MUST(removed->addComponent(Rectangle{2, 2}));
    MUST(last->addComponent(Rectangle{3, 3}));

    int visits = 0;
    std::thread worker([&] { game.each<Transform>([&](Transform&) { ++visits; }); });
    worker.join();
    CHECK(visits == 0);
    game.each<Transform, const Rectangle>([&](Transform& transform, const Rectangle& rectangle) {
        ++visits;
        transform.position.x = rectangle.width;
        if (rectangle.width == 1) {
            auto* added = MUST(game.createObject("added"));
            MUST(added->addComponent(Rectangle{4, 4}));
            MUST(game.destroyObject(empty->id()));
            MUST(game.destroyObject(removed->id()));
            MUST(game.destroyObject(first->id()));
        }
    });
    CHECK(visits == 2 && last->transform().position.x == 3);
    visits = 0;
    game.each([&] { ++visits; });
    CHECK(visits == 2);

    auto snapshot = MUST(game.serializeGame());
    visits = 0;
    game.each<const Transform>([&](const Transform&) {
        ++visits;
        MUST(game.deserializeGame(snapshot));
    });
    CHECK(visits == 1);
}

int main(int argc, char** argv) {
    CHECK(argc == 2);
    checkIteration();
    for (const auto* file : {"catalog.asav"
#if ALPHA_DOCUMENT_FORMATS
                             , "catalog.json", "catalog.cbor"
#endif
    }) {
        auto game = MUST(Runtime::create({.workers = 2, .headless = true}));
        std::uint64_t id{};
        if (std::string_view(argv[1]) == "save") {
            auto* player = MUST(game.createObject("player"));
            populate(*player);
            MUST(game.saveGame(file, player->id()));
        } else {
            MUST(game.loadGame(file, id));
            auto* player = game.findObject(id);
            CHECK(player);
            checkPlayer(*player);
            auto bytes = MUST(game.serializeGame());
            auto name = bytes.find("Inventory");
            CHECK(name != std::string::npos);
            bytes[name] = 'X';
            auto invalid = game.deserializeGame(bytes);
            CHECK(!invalid && invalid.error().contains("Unknown component"));
            CHECK(game.findObject(id) == player);
        }
    }
}
