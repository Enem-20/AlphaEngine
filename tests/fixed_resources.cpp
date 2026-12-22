#include "Check.hpp"
#include <Alpha/Engine/FixedAtlas.hpp>
#include <Alpha/Engine/FixedResources.hpp>
#include <cstdint>
#include <cstring>

using namespace Alpha::Engine;

namespace {
void atlas() {
    FixedAtlas<2> pages;
    CHECK_ERROR(pages.insert({}));
    CHECK(!pages.size() && !pages.page(0).valid());
    const std::uint8_t rgba[]{255, 0, 0, 255, 0, 255, 0, 0};
    auto red = MUST(pages.insert({nullptr, 2, 1, 1, rgba}));
    CHECK(red.page == 0 && red.area.w == 2 && red.area.h == 1);
    CHECK(pages.page(0).pixels[0] == pixel(0xff0000) && pages.page(0).pixels[1] == 0);
    std::uint16_t row[254]{};
    row[253] = pixel(0x0000ff);
    auto blue = MUST(pages.insert({row, 254, 1, 1}));
    CHECK(blue.area.u == 2 && blue.area.v == 0 && pages.page(0).pixels[255] == row[253]);
    CHECK(pages.page(0).revision == 2);
    static std::uint16_t full[256 * 256]{};
    auto lower = MUST(pages.insert({full, 256, 255, 1}));
    CHECK(lower.page == 0 && lower.area.v == 1);
    auto last = MUST(pages.insert({full, 256, 256, 1}));
    CHECK(last.page == 1 && pages.size() == 2);
    CHECK_ERROR(pages.insert({row, 1, 1, 1}));
    CHECK(pages.page(1).revision == 1 && !pages.page(2).valid());
}

enum class Side : unsigned short { Left = 258, Right = 1122 };
struct Point { char id; int x; };
struct State {
    static constexpr auto type = "Game.State.v1";
    Point points[2];
    Side side;
    bool active;
    float time;
};
struct Other { static constexpr auto type = "Game.Other.v1"; int x; };
struct Raw { int x; int* pointer; };
struct Owner {
    explicit Owner(unsigned& count) noexcept : count_(count) { ++count_; }
    Owner(const Owner&) = delete;
    ~Owner() { --count_; }
private:
    unsigned& count_;
};
class Secret {
    unsigned value_{};
public:
    explicit Secret(unsigned value = 0) noexcept : value_(value) {}
    unsigned value() const { return value_; }
    static decltype(auto) fields(auto& self, auto visit) { return visit(self.value_); }
};
#if ALPHA_HAS_STATIC_REFLECTION
class Progress {
    int score_{};
    bool unlocked_[2]{};
    [[=transient]] int* cache_{};
public:
    static constexpr auto type = "Game.Progress.v1";
    explicit Progress(int score = 0, int* cache = nullptr) noexcept
        : score_(score), unlocked_{score >= 10, score >= 50}, cache_(cache) {}
    int score() const { return score_; }
    bool unlocked(unsigned i) const { return unlocked_[i]; }
    auto cache() const { return cache_; }
};
struct Legacy {
    static constexpr auto type = "Game.Progress.v1";
    int score;
    bool unlocked[2];
};

void reflectedResources() {
    static_assert(fixedSchema<Legacy>() == fixedSchema<Progress>());
    struct Bits { unsigned value : 3; };
    struct Reference { int& value; };
    static_assert(!fixedSchema<Bits>() && !fixedSchema<Reference>());
    unsigned char bytes[64]{};
    FixedResources<2, 128> resources;
    int local = 44;
    auto handle = MUST(resources.emplace<Progress>("progress", 7, &local));
    const auto length = MUST(saveFixed(bytes, sizeof(bytes), Legacy{32, {true, false}}));
    CHECK(length == FixedWriter::headerSize + 6);
    CHECK_ERROR(resources.restore<Progress>("progress", bytes, length - 1));
    CHECK(resources.get(handle)->score() == 7);
    MUST(resources.restore<Progress>("progress", bytes, length));
    CHECK(resources.get(handle)->score() == 32 && resources.get(handle)->cache() == &local);
    CHECK(resources.get(handle)->unlocked(0) && !resources.get(handle)->unlocked(1));
    auto n = MUST(resources.save<Progress>("progress", bytes, sizeof(bytes)));
    CHECK(n == length);
    auto copy = MUST(resources.restore<Progress>("copy", bytes, n));
    CHECK(resources.get(copy)->score() == 32 && !resources.get(copy)->cache());
    Legacy previous{};
    MUST(loadFixed(bytes, n, previous));
    CHECK(previous.score == 32 && previous.unlocked[0] && !previous.unlocked[1]);
}
#endif
struct alignas(32) Wide { int value; };

void archives() {
    static_assert(fixedSchema<int>() != fixedSchema<unsigned>());
    static_assert(fixedSchema<Point>() != fixedSchema<Other>());
    const State state{{{'A', 0x01020304}, {'B', -2}}, Side::Right, true, 2.5f};
    unsigned char bytes[256]{};
    const unsigned length = MUST(saveFixed(bytes, sizeof(bytes), state));
    CHECK(length == FixedWriter::headerSize + 17);
    const unsigned char expected[]{'A', 4, 3, 2, 1, 'B', 254, 255, 255, 255, 98, 4, 1, 0, 0, 32, 64};
    CHECK(std::memcmp(bytes + FixedWriter::headerSize, expected, sizeof(expected)) == 0);
    State loaded{};
    MUST(loadFixed(bytes, length, loaded));
    CHECK(loaded.points[0].id == 'A' && loaded.points[0].x == 0x01020304);
    CHECK(loaded.points[1].id == 'B' && loaded.points[1].x == -2);
    CHECK(loaded.active && loaded.side == Side::Right && loaded.time == 2.5f);
    loaded.points[0].x = 22;
    for (unsigned i = 0; i < length; ++i) {
        CHECK_ERROR(loadFixed(bytes, i, loaded));
        bytes[i] ^= 1;
        CHECK_ERROR(loadFixed(bytes, length, loaded));
        bytes[i] ^= 1;
        CHECK(loaded.points[0].x == 22);
    }
    CHECK_ERROR(loadFixed(nullptr, length, loaded));
    CHECK_ERROR(loadFixed(bytes, length + 1, loaded));
    CHECK_ERROR(loadFixed(bytes, length, loaded.points[0]));
    CHECK_ERROR(saveFixed(nullptr, sizeof(bytes), state));
    CHECK_ERROR(saveFixed(bytes, length - 1, state));
    CHECK_ERROR(saveFixed(bytes, sizeof(bytes), Raw{1, &loaded.points[0].x}));

    const auto secretSize = MUST(saveFixed(bytes, sizeof(bytes), Secret{101}));
    Secret secret;
    MUST(loadFixed(bytes, secretSize, secret));
    CHECK(secret.value() == 101);

    FixedWriter writer{bytes, sizeof(bytes), 12};
    const unsigned long long ticks = 0x123456789abcdef0ull;
    MUST(writer.write(state, ticks));
    MUST(writer(true));
    const auto total = MUST(writer.finish());
    CHECK(total == length + 9);
    FixedReader bad{bytes, total, 13};
    CHECK(!bad.valid());
    CHECK_ERROR(bad.read(loaded));
    CHECK_ERROR(bad.finish());
    FixedReader reader{bytes, total, 12};
    unsigned long long readTicks{};
    CHECK(reader.valid());
    MUST(reader.read(loaded, readTicks));
    CHECK(reader.remaining() == 1 && readTicks == ticks);
    CHECK_ERROR(reader.finish());
    bool flag = false;
    MUST(reader(flag));
    CHECK(flag);
    MUST(reader.finish());
    CHECK_ERROR(reader.read(flag));
    CHECK_ERROR(reader.finish());

    struct Pair { unsigned a; bool b; };
    FixedWriter invalid{bytes, sizeof(bytes), fixedSchema<Pair>()};
    MUST(invalid(111u, static_cast<unsigned char>(2)));
    Pair pair{1, false};
    CHECK_ERROR(loadFixed(bytes, MUST(invalid.finish()), pair));
    CHECK(pair.a == 1 && !pair.b);
}

void pool() {
    FixedResources<4, 96, 8> resources, other;
    CHECK_ERROR(resources.add(nullptr, 2));
    CHECK_ERROR(resources.add("", 3));
    CHECK_ERROR(resources.add("longname", 4));
    CHECK_ERROR(resources.remove("a"));
    CHECK(!resources.get(FixedHandle<int>{}));
    auto a = MUST(resources.add("a", 1));
    auto e = MUST(resources.add("e", 2));
    auto i = MUST(resources.add("i", 3));
    auto m = MUST(resources.add("m", 4));
    CHECK(resources.size() == 4 && resources.usedBytes() == 16);
    CHECK_ERROR(resources.add("q", 5));
    CHECK_ERROR(resources.add("e", 20));
    CHECK_ERROR(resources.load<float>("a"));
    CHECK_ERROR(resources.handle<Other>("m"));
    CHECK(!other.get(a));
    const auto& view = resources;
    CHECK(*MUST(view.load<int>("m")) == 4 && *view.get(i) == 3);
    CHECK(MUST(view.handle<int>("e")) == e);
    auto* hole = resources.get(e);
    MUST(resources.remove("e"));
    CHECK(!resources.get(e));
    CHECK(MUST(resources.handle<int>("m")) == m);
    CHECK_ERROR(resources.add("m", 60));
    auto q = MUST(resources.add("q", 81));
    CHECK(resources.get(q) == hole && *resources.get(q) == 81);
    CHECK(!resources.get(e) && *resources.get(m) == 4);
    resources.clear();
    CHECK(resources.size() == 0 && resources.usedBytes() == 0);
    for (unsigned j = 0; j < 64; ++j) {
        auto current = MUST(resources.add("a", static_cast<int>(j)));
        CHECK(!resources.get(a) && current != a);
        MUST(resources.remove("a"));
        CHECK(!resources.get(current));
    }
}

void storage() {
    unsigned alive = 0;
    alignas(32) unsigned char arena[65]{};
    {
        FixedResources<4> pool{arena + 1, 63};
        CHECK(pool.capacityBytes() == 63);
        auto first = MUST(pool.add("wide", Wide{42}));
        CHECK(reinterpret_cast<std::uintptr_t>(pool.get(first)) % 32 == 0);
        CHECK_ERROR(pool.add("wide2", Wide{}));
        auto small = MUST(pool.emplace<Owner>("small", alive));
        CHECK(pool.get(small) && alive == 1);
        MUST(pool.remove("small"));
        CHECK(alive == 0);
        MUST(pool.emplace<Owner>("small", alive));
        CHECK(pool.get(first)->value == 42 && alive == 1);
    }
    CHECK(alive == 0);
    FixedResources<4> absent{nullptr, sizeof(arena)};
    CHECK(!absent.capacityBytes());
    CHECK_ERROR(absent.add("missing", 1));

    FixedResources<2, 96> resources;
    unsigned char bytes[80]{};
    auto h = MUST(resources.add("player", Point{'p', 4}));
    const auto length = MUST(resources.save<Point>("player", bytes, sizeof(bytes)));
    resources.get(h)->x = 9;
    CHECK_ERROR(resources.restore<Point>("player", bytes, length - 1));
    CHECK(resources.get(h)->x == 9);
    CHECK_ERROR(resources.restore<Point>("invalid", bytes, length - 1));
    CHECK(resources.size() == 1 && resources.usedBytes() == sizeof(Point));
    auto copy = MUST(resources.restore<Point>("copy", bytes, length));
    CHECK(resources.get(copy)->x == 4);
    auto restored = MUST(resources.restore<Point>("player", bytes, length));
    CHECK(h == restored && resources.get(h)->x == 4);
    CHECK_ERROR(resources.restore<int>("player", bytes, length));
}
}

int main() {
    atlas();
    archives();
#if ALPHA_HAS_STATIC_REFLECTION
    reflectedResources();
#endif
    pool();
    storage();
}
