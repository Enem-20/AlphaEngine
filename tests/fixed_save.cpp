#include "Check.hpp"
#include <Alpha/Engine/FixedSceneSave.hpp>
#include <cstdint>
#include <cstring>

using namespace Alpha::Engine;

namespace {
struct Position { int x, y; };
struct Words { Position point; float speed; unsigned count; };
struct Reordered {
    unsigned first{}, second{};
    static constexpr auto fields(auto& value, auto visit) { return visit(value.second, value.first); }
};
struct Padded { bool flag; unsigned count; };
#if ALPHA_HAS_STATIC_REFLECTION
static_assert(fixed_detail::wordRecord<Words>());
struct WithTransient { unsigned first; [[= transient]] unsigned cache; };
static_assert(!fixed_detail::wordRecord<WithTransient>());
#endif
static_assert(!fixed_detail::wordRecord<Reordered>());
static_assert(!fixed_detail::wordRecord<Padded>());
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

void wireLayout() {
    alignas(8) unsigned char storage[64]{};
    auto* bytes = storage + 1;
    FixedWriter writer{bytes, sizeof(storage) - 1, 4};
    MUST(writer.write(std::uint16_t{0x1234}, 0x78563412u, 0x8877665544332211ull, 1.f, true));
    const auto size = MUST(writer.finish());
    constexpr unsigned char expected[]{
        0x34, 0x12, 0x12, 0x34, 0x56, 0x78, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
        0, 0, 0x80, 0x3f, 1
    };
    CHECK(size == FixedReader::headerSize + sizeof(expected));
    CHECK(std::memcmp(bytes + FixedReader::headerSize, expected, sizeof(expected)) == 0);
    FixedReader reader{bytes, size, 4};
    std::uint16_t small{};
    unsigned medium{};
    unsigned long long large{};
    float value{};
    bool flag{};
    MUST(reader.read(small, medium, large, value, flag));
    MUST(reader.finish());
    CHECK(small == 0x1234 && medium == 0x78563412u && large == 0x8877665544332211ull);
    CHECK(value == 1.f && flag);

    // Boolean fast paths use the same wire format and sticky failure as
    // status-returning operations, including invalid bool encodings.
    FixedWriter shortWriter{bytes, FixedWriter::headerSize + 1, 4};
    CHECK(shortWriter.tryWrite(std::uint8_t{2}));
    auto length = MUST(shortWriter.finish());
    CHECK(!shortWriter.tryWrite(true) && !shortWriter.valid());
    CHECK_ERROR(shortWriter.finish());
    FixedReader invalid{bytes, length, 4};
    CHECK(!invalid.tryRead(flag) && !invalid.valid());
    CHECK_ERROR(invalid.read(flag));
}

void packedRecords() {
    constexpr Words input{{-2, 8}, 1.25f, 17};
    constexpr Reordered pair{5, 6};
    alignas(8) unsigned char buffer[64]{}, reference[64]{};
    for (unsigned offset = 0; offset < 4; ++offset) {
        auto* bytes = buffer + offset;
        FixedWriter expected{reference, sizeof(reference), 17};
        MUST(expected.write(input.point.x, input.point.y, input.speed, input.count, pair.second, pair.first));
        const auto size = MUST(expected.finish());
        auto counter = FixedWriter::measure(17);
        MUST(counter.write(input, pair));
        CHECK(MUST(counter.finish()) == size);
        FixedWriter writer{bytes, size, 17};
        MUST(writer.write(input, pair));
        CHECK(MUST(writer.finish()) == size && !std::memcmp(reference, bytes, size));
        Words out{};
        Reordered restored{};
        FixedReader reader{bytes, size, 17};
        MUST(reader.read(out, restored));
        MUST(reader.finish());
        CHECK(out.point.x == -2 && out.point.y == 8 && out.speed == input.speed && out.count == 17);
        CHECK(restored.first == 5 && restored.second == 6);
        FixedWriter shortWrite{bytes, FixedWriter::headerSize + sizeof(input) - 1, 17};
        CHECK_ERROR(shortWrite.write(input));
        auto shortRead = FixedReader::nested(bytes + FixedReader::headerSize, sizeof(input) - 1, 0);
        CHECK_ERROR(shortRead.read(out));
    }
}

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

#if !ALPHA_PS1
void deferredColumns() {
    using Sparse = BasicScene<detail::ScenePolicy<128, true, 128, Position>, Position, Ordinary>;
    Sparse source, restored;
    for (unsigned i = 0; i < 65; ++i) CHECK(source.createObject());
    auto* last = source.findObject(65);
    auto* position = last->addComponent(Position{3, 7});
    CHECK(position);
    unsigned char bytes[2048]{};
    CHECK_ERROR(saveFixedScene(source, position, sizeof(bytes)));
    auto size = MUST(saveFixedScene(source, bytes, sizeof(bytes)));
    MUST(loadFixedScene(restored, bytes, size));
    CHECK(!restored.findObject(1)->getComponent<Position>());
    auto* item = restored.findObject(65);
    CHECK(item->getComponent<Position>()->y == 7);
    CHECK(item->removeComponent<Position>() && item->addComponent(Position{9, 0}));
    unsigned seen{};
    restored.each<Position>([&](Position& p) { CHECK(p.x == 9); ++seen; });
    CHECK(seen == 1);
}
#endif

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
    wireLayout();
    packedRecords();
    saveAndLoad();
    malformed();
#if !ALPHA_PS1
    deferredColumns();
#endif
}
