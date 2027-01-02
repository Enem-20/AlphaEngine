#include "Check.hpp"
#include <Alpha/Contracts/Rectangle.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <thread>

using namespace Alpha::Engine;

void populate(GameObject&);
void checkPlayer(GameObject&);

namespace {
struct WrongLayout {
    static constexpr auto type = Rectangle::type;
    char bytes[sizeof(Rectangle) + 1];
};

template<char Key, int Module = 0> struct Slot {
    // Different modules can supply the same bytes at unrelated addresses.
    static constexpr char type[] = {'S', Key, 0};
    int value{};
};

template<char Key> struct SameSuffix {
    static constexpr char type[] = {Key, '.', 'd', 'a', 't', 'a', 0};
    int value{};
};

void checkLookup(GameObject& object) {
    static_assert(&Slot<'D'>::type[0] != &Slot<'D', 1>::type[0]);
    const auto checkName = [&] {
        auto* other = object.getComponent<Slot<'D', 1>>();
        CHECK(other && static_cast<void*>(other) == object.getComponent<Slot<'D'>>());
        CHECK(!object.getComponent<Slot<'C'>>());
    };
    MUST(object.addComponent(Slot<'D'>{4}));
    checkName();
    MUST(object.addComponent(Slot<'B'>{2}));
    MUST(object.addComponent(Slot<'F'>{6}));
    checkName();
    // Equal-length names sharing the same suffix must still be checked in full.
    auto* first = MUST(object.addComponent(SameSuffix<'X'>{7}));
    CHECK(!object.getComponent<SameSuffix<'Y'>>());
    CHECK_ERROR(object.addComponent(SameSuffix<'X'>{8}));
    CHECK(object.getComponent<SameSuffix<'X'>>() == first && first->value == 7);
    MUST(object.addComponent(Slot<'A'>{1}));
    MUST(object.addComponent(Slot<'E'>{5}));
    checkName();
    auto* second = MUST(object.addComponent(SameSuffix<'Y'>{9}));
    MUST(object.removeComponent<SameSuffix<'X'>>());
    CHECK(!object.getComponent<SameSuffix<'X'>>());
    CHECK(object.getComponent<SameSuffix<'Y'>>() == second && second->value == 9);
    MUST(object.addComponent(SameSuffix<'X'>{10}));
    CHECK(object.getComponent<SameSuffix<'X'>>()->value == 10);
    CHECK(object.getComponent<Slot<'A'>>()->value == 1);
    CHECK(object.getComponent<Slot<'F'>>()->value == 6);
    CHECK(!object.getComponent<Slot<'G'>>());
}
}

static void checkIteration() {
    auto game = MUST(Runtime::create({.workers = 2, .headless = true}));
    auto saved = MUST(game.resources().emplace<int>("scope", 42));
    auto initial = MUST(game.serializeGame());
    auto* lookup = MUST(game.createObject("lookup"));
    checkLookup(*lookup);
    MUST(game.destroyObject(lookup->id()));
    CHECK_ERROR(game.endGameScope());
    for (int i = 0; i < 3; ++i) {
        MUST(game.beginGameScope());
        CHECK_ERROR(game.beginGameScope());
        auto hostObject = [](std::uint64_t) { return false; };
        auto* frame = &game.draw();
        CHECK_ERROR(game.withGameView(false, false, hostObject, [&]() -> Status {
            CHECK(!game.gameViewVisible() && frame != &game.draw());
            CHECK_ERROR(game.endGameScope());
            return fail("Aborted game tick");
        }));
        CHECK(game.gameViewVisible() && frame == &game.draw());
        MUST(game.withGameView(false, false, hostObject, [&] { return game.tick(.016f, false); }));
        MUST(game.withGameView(true, false, hostObject, [&] {
            CHECK(game.gameViewVisible() && frame == &game.draw());
            return game.tick(.016f, false);
        }));
        auto scoped = game.resources();
        MUST(scoped.emplace<int>("scope", 13));
        auto* temporary = MUST(game.createObject("temporary"));
        MUST(temporary->addComponent(Rectangle{1, 2}));
        MUST(game.withGameView(false, false, nullptr, [&] {
            CHECK(!game.gameViewVisible() && frame != &game.draw());
            CHECK(game.findObject(temporary->id()) == temporary);
            return game.tick(.016f, true);
        }));
        CHECK(game.gameViewVisible() && frame == &game.draw());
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
    CHECK(!first->getComponent<WrongLayout>());
    CHECK(first->getComponent<Rectangle>()->width == 1);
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
