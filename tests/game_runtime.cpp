#include "Check.hpp"
#include <Alpha/Engine/GameScene.hpp>
#include <Alpha/Engine/InlineJobs.hpp>
#include <Alpha/Engine/detail/TypedScene.hpp>
#include <cstring>

using namespace Alpha::Engine;

namespace {
struct Move {
    static constexpr auto type = "tests.move.v1";
    int state{};
    void Update(FixedScriptContext& self, float) {
        ++state;
        self.transform().position.x += 2;
    }
};
using Desktop = detail::TypedScene<detail::GameScenePolicy<GameLimits::objects>, Move>;
using Console = detail::TypedScene<detail::GameScenePolicy<128, false>, Move>;

void growth() {
    Desktop game;
    auto* first = MUST(game.createObject());
    auto* velocity = first->addComponent(Move{});
    for (unsigned i = 1; i < 2050; ++i) {
        auto* next = MUST(game.createObject());
        CHECK(next->addComponent(Move{int(i)}));
    }
    CHECK(game.scene().size() == 2050 && game.findObject(1) == first);
    CHECK(velocity && velocity == first->getComponent<Move>());
    InlineJobs jobs;
    MUST(game.tick(1.f, {}, jobs));
    unsigned n{};
    game.scene().each<Transform, Move>([&](const Transform& position, const Move& move) {
        CHECK(position.position.x == 2 && move.state == int(++n));
    });
    CHECK(n == 2050);
    MUST(game.destroyObject(65));
    CHECK(!game.findObject(65) && !game.scene().objectAt(64));
    auto* replacement = MUST(game.createObject());
    CHECK(replacement->id() != 65 && game.findObject(replacement->id()) == replacement);
    CHECK(!replacement->getComponent<Move>() && !game.findObject(65));
    CHECK(!game.scene().reserve(~0u));
    MUST(game.shutdown());
}

void exchange() {
    unsigned char bytes[16384]{}, copy[16384]{};
    Desktop pc;
    Console console;
    for (unsigned i = 0; i < 128; ++i) CHECK(MUST(pc.createObject())->addComponent(Move{int(i)}));
    MUST(pc.destroyObject(63));
    MUST(pc.destroyObject(68));
    auto* replacement = MUST(pc.createObject());
    CHECK(replacement->addComponent(Move{900}));
    const auto id = replacement->id();
    unsigned points = 17;
    auto size = MUST(pc.saveGame(bytes, sizeof(bytes), points));
    points = 0;
    MUST(console.loadGame(bytes, size, points));
    CHECK(points == 17 && console.scene().size() == 127);
    CHECK(!console.findObject(63) && !console.findObject(68));
    CHECK(console.findObject(id)->getComponent<Move>()->state == 900);
    CHECK(size == MUST(console.saveGame(copy, sizeof(copy), points)));
    CHECK(!std::memcmp(bytes, copy, size));
    CHECK(MUST(console.createObject())->id() == MUST(pc.createObject())->id());
    CHECK_ERROR(console.createObject());
    MUST(pc.createObject());
    auto tooMany = MUST(pc.saveGame(copy, sizeof(copy), 24u));
    CHECK_ERROR(console.loadGame(copy, tooMany, points));
    CHECK(console.scene().size() == 128 && points == 17);
    auto* object = pc.findObject(1);
    auto& field = object->getComponent<Move>()->state;
    CHECK_ERROR(pc.saveGame(&field, sizeof(copy), points));
    CHECK_ERROR(pc.loadGame(bytes, size, field));
    CHECK(!field && pc.scene().size() == 129);
    MUST(pc.loadGame(bytes, size, points));
    CHECK(pc.scene().size() == 127 && !pc.findObject(129) && pc.findObject(1) == object);
    CHECK(pc.findObject(128)->getComponent<Move>()->state == 127);
    bytes[size - 1] ^= 1;
    CHECK_ERROR(pc.loadGame(bytes, size, points));
    CHECK(pc.scene().size() == 127 && points == 17);
}

void previousGame() {
    unsigned char bytes[256]{};
    detail::TypedScene<detail::ScenePolicy<10, false, 10>, Move> old;
    CHECK(MUST(old.createObject())->addComponent(Move{12}));
    auto size = MUST(old.saveGame(bytes, sizeof(bytes)));
    Desktop game;
    CHECK_ERROR(game.loadGame(bytes, size));
    MUST(loadFixedScene<10>(game.scene(), bytes, size));
    CHECK(game.findObject(1)->getComponent<Move>()->state == 12);
    auto n = MUST(saveFixedScene<10>(game.scene(), bytes, sizeof(bytes)));
    MUST(old.loadGame(bytes, n));
    MUST(game.destroyObject(1));
    auto id = MUST(game.createObject())->id();
    CHECK(id != 1);
    n = MUST(saveFixedScene<10>(game.scene(), bytes, sizeof(bytes)));
    CHECK_ERROR(old.loadGame(bytes, n));
    Console other;
    MUST(other.loadGame(bytes, n));
    CHECK(other.findObject(id) && !other.findObject(1));
}
}

int main() {
    growth();
    exchange();
    previousGame();
}
