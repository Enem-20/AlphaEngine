#include "Check.hpp"
#include <Alpha/Engine/FixedSceneSave.hpp>

using namespace Alpha::Engine;

namespace {
struct Position { int x, y; };
struct Ordinary { int state, other; };
struct ScriptState {
    struct { unsigned elapsed; int offsets[2]; } state{};
    int transient = 12;
    void Update(float) {}
};
struct Whole {
    static constexpr bool saveState = true;
    int state{}, extra{};
    void Start() {}
};
struct Volatile {
    static constexpr bool saveState = false;
    int state = 7;
    void Start() {}
};
struct Reset {
    int elapsed = 8;
    void Update(float) {}
};
struct Bad { int* link; };

using Scene = FixedScene<5, Position, Ordinary, ScriptState, Whole, Volatile, Reset, Bad>;
struct Score { unsigned long long ticks; bool complete; };

void saveAndLoad() {
    Scene scene;
    auto* first = scene.createObject();
    auto* second = scene.createObject();
    auto* third = scene.createObject();
    auto* fourth = scene.createObject();
    CHECK(first && second && third && fourth);
    CHECK(first->addComponent(Position{11, 19}));
    CHECK(first->addComponent(Ordinary{123, 321}));
    CHECK(first->addComponent(ScriptState{{19, {91, 92}}, 100}));
    CHECK(first->addComponent(Whole{13, 14}));
    CHECK(first->addComponent(Volatile{90}));
    CHECK(first->addComponent(Reset{80}));
    auto stale = second->id();
    CHECK(scene.destroyObject(*second));
    second = scene.createObject();
    CHECK(second && second->id() != stale);
    CHECK(second->addComponent(Position{22, 24}));
    second->setActive(false);
    const unsigned firstId = first->id(), secondId = second->id();
    CHECK(scene.destroyObject(*fourth) && scene.destroyObject(*third));

    unsigned char bytes[512]{};
    Score score{0x8877665544332211ull, true};
    unsigned values[]{33, 44, 55};
    const unsigned n = MUST(saveFixedScene(scene, bytes, sizeof(bytes), score, values));
    CHECK(n < sizeof(Scene));
    Scene restored;
    for (unsigned i = 0; i < 5; ++i) {
        auto* object = restored.createObject();
        CHECK(object && object->addComponent(Reset{18}));
    }
    score = {};
    values[2] = 0;
    CHECK_ERROR(loadFixedScene(restored, bytes, n - 1, score, values));
    CHECK_ERROR(loadFixedScene(restored, bytes, n, score));
    CHECK(restored.size() == 5 && score.ticks == 0);
    bytes[n - 1] ^= 1;
    CHECK_ERROR(loadFixedScene(restored, bytes, n, score, values));
    CHECK(restored.size() == 5 && score.ticks == 0 && values[2] == 0);
    bytes[n - 1] ^= 1;
    MUST(loadFixedScene(restored, bytes, n, score, values));
    CHECK(score.ticks == 0x8877665544332211ull && score.complete && values[2] == 55);
    CHECK(restored.size() == 2 && !restored.findObject(stale));
    auto* a = restored.findObject(firstId);
    auto* b = restored.findObject(secondId);
    CHECK(a && b && a->getComponent<Position>()->x == 11 && b->getComponent<Position>()->y == 24);
    CHECK(a->active() && !b->active());
    CHECK(a->getComponent<Ordinary>()->other == 321);
    CHECK(a->getComponent<ScriptState>()->state.elapsed == 19);
    CHECK(a->getComponent<ScriptState>()->state.offsets[1] == 92);
    CHECK(a->getComponent<ScriptState>()->transient == 12);
    CHECK(a->getComponent<Whole>()->state == 13 && a->getComponent<Whole>()->extra == 14);
    CHECK(a->getComponent<Volatile>()->state == 7);
    CHECK(a->getComponent<Reset>()->elapsed == 8 && !b->getComponent<Reset>());
    for (int i = 0; i < 3; ++i) CHECK(restored.createObject()->id() == scene.createObject()->id());
    CHECK(!restored.createObject());
    CHECK_ERROR(saveFixedScene(scene, bytes, n - 1, score, values));
    CHECK_ERROR(saveFixedScene(scene, &scene, sizeof(scene)));
    CHECK(first->addComponent(Bad{}));
    CHECK_ERROR(saveFixedScene(scene, bytes, sizeof(bytes)));
}

void malformed() {
    using Small = FixedScene<3, int>;
    unsigned char bytes[256]{};
    Small scene;
    auto* first = scene.createObject();
    CHECK(first && first->addComponent(72));
    const auto n = MUST(saveFixedScene(scene, bytes, sizeof(bytes)));
    const auto schema = fixed_detail::read<unsigned>(bytes + 4);
    auto reject = [&](auto... payload) {
        FixedWriter writer{bytes, sizeof(bytes), schema};
        MUST(writer.write(payload...));
        CHECK_ERROR(loadFixedScene(scene, bytes, MUST(writer.finish())));
        CHECK(scene.size() == 1 && scene.findObject(1) == first && *first->getComponent<int>() == 72);
    };
    reject(4u, 0u);
    reject(1u, 2u);
    reject(1u, 1u, 0u, false);
    reject(2u, 1u, 1u, 4u, false);
    reject(2u, 1u, 3u, 1u, true, 5);
    reject(1u, 1u, 1u, true, true);
    reject(1u, 1u, 1u, true, false, 5);
    reject(1u, 1u, 1u, true, static_cast<unsigned char>(2));
    reject(1u, 1u, 1u, static_cast<unsigned char>(2));
    CHECK(n > FixedReader::headerSize);
    Small empty;
    auto length = MUST(saveFixedScene(empty, bytes, sizeof(bytes)));
    MUST(loadFixedScene(scene, bytes, length));
    CHECK(!scene.size() && !scene.findObject(1));
    CHECK(scene.createObject()->id() == 1);
}
}

int main() {
    saveAndLoad();
    malformed();
}
