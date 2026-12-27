#include "Check.hpp"
#include <Alpha/Engine/Document.hpp>

#include <limits>
#include <list>

namespace Alpha::Engine::binary {
template<> inline constexpr ContainerSchema containerSchema<std::list<int>>{ContainerKind::Sequence, 'l', 2 * sizeof(void*)};
}

using namespace Alpha::Engine;
using Alpha::Json::Array;
using Alpha::Json::Object;

namespace {

enum class Mode : std::uint8_t { idle, active };
enum Rank { novice, expert };

struct Player {
    static constexpr auto type = "Player.v1";
    std::string name;
    std::map<std::string, int> items;
    std::optional<Mode> mode;
    Value metadata;
    bool operator==(const Player&) const = default;
};

struct Hidden {
    static auto fields(auto& self) { return std::tie(self.y, self.x); }
    int x, y;
    bool operator==(const Hidden&) const = default;
};

void namedProperties() {
    const Value metadata = Object{{"tags", Array{false, nullptr, 3.25}}, {"id", UINT64_MAX}};
    const Player player{"Лев", {{"key", 2}}, Mode::active, metadata};
    const auto value = MUST(toValue(player));
    const Object expected{{"name", "Лев"}, {"items", Object{{"key", 2}}},
                          {"mode", 1}, {"metadata", metadata}};
    CHECK(value == Value(expected));
    CHECK(MUST(fromValue<Player>(value)) == player);
    CHECK(MUST(toValue(metadata)) == metadata && MUST(fromValue<Value>(metadata)) == metadata);
    CHECK(MUST(fromValue<Player>(MUST(toValue(Player{})))) == Player{});

    auto invalid = expected;
    invalid.erase("mode");
    CHECK_ERROR(fromValue<Player>(invalid));
    invalid.emplace("unknown", 1);
    CHECK_ERROR(fromValue<Player>(invalid));
    invalid.emplace("mode", nullptr);
    CHECK_ERROR(fromValue<Player>(invalid));
    invalid = expected;
    invalid["items"] = Array{1, 2};
    CHECK_ERROR(fromValue<Player>(invalid));
}

void containers() {
    const std::list<int> list{4, 2, 7};
    const auto bytes = MUST(serialize(list));
    CHECK(MUST(deserialize<std::list<int>>(bytes)) == list);
    CHECK_ERROR(deserialize<std::vector<int>>(bytes));
    CHECK(MUST(fromValue<std::list<int>>(MUST(toValue(list)))) == list);

    struct Data {
        std::array<int, 3> sizes;
        char bytes[4];
        std::vector<bool> flags;
        std::unordered_set<std::string> names;
        std::unordered_map<std::string, std::set<int>> groups;
        std::map<int, std::pair<bool, double>> table;
        std::tuple<Rank, std::string, Hidden> properties;
        bool operator==(const Data&) const = default;
    };
    const Data data{{3, 5, 6}, "hi", {false, true}, {"a", "b"}, {{"a", {1, 2}}},
                    {{7, {true, -1.5}}}, {expert, std::string("a\0b", 3), Hidden{9, 2}}};
    const auto value = MUST(toValue(data));
    CHECK(MUST(fromValue<Data>(value)) == data);
    const Value table = Array{Array{7, Array{true, -1.5}}};
    CHECK(value.find("table") && *value.find("table") == table);
    CHECK(MUST(toValue(Hidden{9, 2})) == Value(Array{2, 9}));
    CHECK(MUST(toValue(std::tuple<>{})) == Value(Array{}));
    CHECK(MUST(fromValue<std::tuple<>>(Array{})) == std::tuple<>{});
    CHECK_ERROR(fromValue<std::array<int, 3>>(Array{1, 2}));
    CHECK_ERROR(fromValue<std::pair<int, int>>(Array{1, 2, 3}));
    CHECK_ERROR(fromValue<std::pair<bool, int>>(Array{1, 2}));
    CHECK_ERROR(toValue(std::pair{std::numeric_limits<double>::infinity(), 2}));
    CHECK_ERROR(fromValue<std::set<int>>(Array{1, 1}));
    CHECK_ERROR(fromValue<std::map<int, int>>(Array{Array{1, 2}, Array{1, 3}}));
}

void nullableValues() {
    using Nested = std::optional<std::optional<int>>;
    const Nested absent, presentNull{std::in_place}, presentValue{std::in_place, 5};
    CHECK(MUST(toValue(absent)) == Value(nullptr));
    CHECK(MUST(toValue(presentNull)) == Value(Array{nullptr}));
    CHECK(MUST(toValue(presentValue)) == Value(Array{5}));
    for (const auto& item : {absent, presentNull, presentValue})
        CHECK(MUST(fromValue<Nested>(MUST(toValue(item)))) == item);
    CHECK_ERROR(fromValue<Nested>(Array{}));
    CHECK_ERROR(fromValue<Nested>(3));
    const std::optional<Value> explicitNull{Value{}};
    CHECK(MUST(fromValue<std::optional<Value>>(MUST(toValue(explicitNull)))) == explicitNull);
}

void numbers() {
    CHECK(MUST(fromValue<std::uint64_t>(MUST(toValue(UINT64_MAX)))) == UINT64_MAX);
    CHECK(MUST(fromValue<std::int64_t>(MUST(toValue(INT64_MIN)))) == INT64_MIN);
    CHECK(MUST(fromValue<float>(-123)) == -123.f);
    CHECK(MUST(fromValue<float>(1.25)) == 1.25f);
    CHECK(MUST(fromValue<std::byte>(255)) == std::byte{255});
    CHECK_ERROR(fromValue<unsigned>(-1));
    CHECK_ERROR(fromValue<std::int64_t>(UINT64_MAX));
    CHECK_ERROR(fromValue<std::int8_t>(128));
    CHECK_ERROR(fromValue<Mode>(256));
    CHECK_ERROR(fromValue<Rank>(77));
    CHECK_ERROR(fromValue<int>(true));
    CHECK_ERROR(fromValue<int>(1.0));
    CHECK_ERROR(fromValue<bool>(1));
    CHECK_ERROR(fromValue<float>(16'777'217));
    CHECK_ERROR(fromValue<float>(std::numeric_limits<double>::max()));
    CHECK_ERROR(fromValue<float>(std::numeric_limits<double>::min()));
    CHECK_ERROR(toValue(std::numeric_limits<double>::infinity()));
    CHECK_ERROR(fromValue<Value>(Array{std::numeric_limits<double>::quiet_NaN()}));
}

void limits() {
    Value tree;
    for (std::size_t i = 0; i < Alpha::Json::maxDepth; ++i) {
        Array next;
        next.push_back(std::move(tree));
        tree = std::move(next);
    }
    CHECK(MUST(fromValue<Value>(MUST(toValue(tree)))) == tree);
    const Player player{"Ada", {}, {}, tree};
    CHECK_ERROR(toValue(player));
    CHECK_ERROR(fromValue<Value>(Array{tree}));
    CHECK_ERROR(toValue(std::vector<char>(binary::maxElements + 1)));
}

}

int main() {
    namedProperties();
    containers();
    nullableValues();
    numbers();
    limits();
}
