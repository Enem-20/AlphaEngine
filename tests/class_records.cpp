#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>

using namespace Alpha::Engine;

namespace {
class Player {
    std::string name;
protected:
    const int hp;
    [[=transient]] void* device = nullptr;
public:
    static inline int initialized{};
    Player(std::string n, int h) : name(std::move(n)), hp(h) { ++initialized; }
    int health() const noexcept { return hp; }
    const std::string& label() const noexcept { return name; }
    void connect(void* handle) { device = handle; }
    bool connected() const { return device; }
};

class Range {
    int low{};
    int high{};
    Range(int a, int b) : low(a), high(b) {}
public:
    Range() = default;
    static Result<Range> restore(int low, int high) {
        if (low > high) return fail("Invalid interval");
        return Range(low, high);
    }
    int length() const { return high - low; }
};

class Profile {
    std::string title;
    std::vector<Player> party;
    [[=transient]] int cached = -1;
public:
    void play() {
        title = "Campaign";
        party.emplace_back("Alex", 55);
        party.back().connect(this);
        cached = 15;
    }
    bool valid() const {
        return cached == -1 && title == "Campaign" && party.size() == 1 &&
               party[0].label() == "Alex" && party[0].health() == 55 && !party[0].connected();
    }
};

void records() {
    Profile data;
    data.play();
    using World = std::tuple<std::optional<Player>, std::array<Player, 2>,
                             std::map<int, Player>, std::map<std::string, Player>>;
    World world{Player{"one", 1}, {Player{"two", 2}, Player{"three", 3}},
                {{1, Player{"four", 4}}}, {{"five", Player{"five", 5}}}};
    auto check = [](const World& restored) {
        CHECK(std::get<0>(restored)->health() == 1 && std::get<1>(restored)[1].health() == 3);
        CHECK(std::get<2>(restored).begin()->second.health() == 4);
        CHECK(std::get<3>(restored).begin()->second.health() == 5);
    };
    CHECK(MUST(deserialize<Profile>(MUST(serialize(data)))).valid());
    check(MUST(deserialize<World>(MUST(serialize(world)))));
    struct Bounds { int low, high; };
    auto invalid = deserialize<Range>(MUST(serialize(Bounds{5, 2})));
    CHECK(!invalid && invalid.error() == "Invalid interval");
    CHECK(MUST(deserialize<Range>(MUST(serialize(Bounds{2, 5})))).length() == 3);
    auto truncated = MUST(serialize(Player{"Jo", 12}));
    truncated.pop_back();
    const auto count = Player::initialized;
    CHECK_ERROR(deserialize<Player>(truncated));
    CHECK(count == Player::initialized);
#if ALPHA_DOCUMENT_FORMATS
    const auto doc = MUST(toValue(data));
    CHECK(!doc.find("cached") && doc.find("party"));
    auto* fields = doc.find("party")->getIf<Alpha::Json::Array>();
    CHECK(fields && fields->size() == 1);
    CHECK(!fields->front().find("device") && fields->front().find("hp") && fields->front().find("name"));
    for (auto format : {"json", "cbor"}) {
        CHECK(MUST(deserialize<Profile>(MUST(serialize(data, format)), format)).valid());
        check(MUST(deserialize<World>(MUST(serialize(world, format)), format)));
        CHECK_ERROR(deserialize<Range>(MUST(serialize(Bounds{5, 2}, format)), format));
        CHECK(MUST(deserialize<Range>(MUST(serialize(Bounds{2, 5}, format)), format)).length() == 3);
    }
    CHECK_ERROR(deserialize<Player>(R"({"hp":-1,"unrelated":2})", "json"));
    CHECK_ERROR(deserialize<Player>(R"({"hp":42,"name":"Alex","device":1})", "json"));
#endif
}

struct Target {
    std::uint64_t id{};
    [[=transient]] GameObject* cached{};
};

void component() {
    auto game = MUST(Runtime::create({.workers = 1, .headless = true}));
    auto* entity = MUST(game.createObject("private"));
    const auto id = entity->id();
    auto* partner = MUST(game.createObject("partner"));
    const auto partnerId = partner->id();
    MUST(entity->addComponent(Target{partnerId, partner}));
    MUST(partner->addComponent(Target{id, entity}));
    auto* player = MUST(entity->addComponent(Player{"Alex", 72}));
    player->connect(entity);
    auto bytes = MUST(game.serializeGame());
    MUST(game.destroyObject(id));
    MUST(game.deserializeGame(bytes));
    const auto* restored = game.findObject(id)->getComponent<Player>();
    CHECK(restored && restored->health() == 72 && !restored->connected());
    auto* link = game.findObject(id)->getComponent<Target>();
    CHECK(link && !link->cached && link->id == partnerId);
    auto* other = game.findObject(link->id);
    CHECK(other && !other->getComponent<Target>()->cached);
    CHECK(game.findObject(other->getComponent<Target>()->id) == game.findObject(id));
    MUST(game.destroyObject(partnerId));
    CHECK(!game.findObject(link->id));
}
}

int main() {
    records();
    component();
}
