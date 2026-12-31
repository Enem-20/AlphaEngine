#include "Check.hpp"
#include <Alpha/Engine/Serialization.hpp>

#include <cstring>

using namespace Alpha::Engine;

namespace {

enum class Mode : std::uint16_t { standby = 0, active = 1000 };

struct Stats {
    std::int32_t score{};
    std::vector<std::string> names;
    bool operator==(const Stats&) const = default;
};

struct Save {
    static constexpr auto type = "Save.v1";
    std::string title;
    std::map<std::string, std::optional<Stats>> players;
    std::array<float, 3> position{};
    std::vector<bool> flags;
    Mode mode{};
    bool operator==(const Save&) const = default;
};

class Private {
    int number = 0;
    std::string label;
public:
    Private() = default;
    Private(int n, std::string s) : number(n), label(std::move(s)) {}
    static auto fields(auto& self) { return std::tie(self.number, self.label); }
    bool operator==(const Private&) const = default;
};

struct Wide {
    std::string type;
    char name[5];
    int grid[2][3];
    int a, b, c, d, e, f, g, h, i, j, k, l, m;
    Private hidden;
    bool operator==(const Wide&) const = default;
};

#if ALPHA_HAS_STATIC_REFLECTION
template<class Count>
struct LargeRecord {
    std::uint8_t n1, n2, n3, n4, n5, n6, n7, n8;
    std::uint8_t n9, n10, n11, n12, n13, n14, n15, n16;
    inline static int ignored = 0;
    std::uint8_t n17, n18, n19, n20, n21, n22, n23, n24;
    std::uint8_t n25, n26, n27, n28, n29, n30, n31, n32;
    std::uint8_t n33, n34, n35, n36, n37, n38, n39, n40;
    std::uint8_t n41, n42, n43, n44, n45, n46, n47, n48;
    std::uint8_t n49, n50, n51, n52, n53, n54, n55, n56;
    std::uint8_t n57, n58, n59, n60, n61, n62, n63, n64;
    Count count;
    std::string label;
    Mode mode;
    bool operator==(const LargeRecord&) const = default;
};

struct ExplicitRecord {
    std::array<std::uint8_t, 64> numbers;
    std::uint16_t count;
    std::string label;
    Mode mode;

    static auto fields(auto& self) {
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            return std::tie(self.numbers[I]..., self.count, self.label, self.mode);
        }(std::make_index_sequence<64>{});
    }
};

void reflectedRecords() {
    using Record = LargeRecord<std::uint16_t>;
    using Changed = LargeRecord<std::int16_t>;
    const auto make = []<class T, std::size_t... I>(std::type_identity<T>, std::index_sequence<I...>) {
        return T{static_cast<std::uint8_t>(I + 1)..., 0x1234, "end", Mode::active};
    };
    const auto record = make(std::type_identity<Record>{}, std::make_index_sequence<64>{});
    const auto bytes = MUST(serialize(record));
    Record::ignored = 77;
    CHECK(MUST(serialize(record)) == bytes);
    CHECK(MUST(deserialize<Record>(bytes)) == record);
    CHECK(Record::ignored == 77);

    ExplicitRecord explicitRecord{{}, 0x1234, "end", Mode::active};
    std::string payload;
    for (std::size_t i = 0; i < explicitRecord.numbers.size(); ++i) {
        explicitRecord.numbers[i] = static_cast<std::uint8_t>(i + 1);
        payload += static_cast<char>(i + 1);
    }
    payload.append("\x34\x12\x03\0\0\0" "end" "\xe8\x03", 11);
    CHECK(bytes.ends_with(payload));
    CHECK(MUST(serialize(explicitRecord)) == bytes);

    const auto changed = MUST(serialize(make(std::type_identity<Changed>{}, std::make_index_sequence<64>{})));
    CHECK(changed.ends_with(payload));
    CHECK(changed != bytes);
    CHECK_ERROR(deserialize<Changed>(bytes));
}
#endif

void roundTrips() {
    const Save state{"game", {{"first", Stats{-42, {"Кит", std::string("a\0b", 3)}}},
                               {"second", std::nullopt}},
                     {1.5f, -3.25f, 1000.f}, {false, true, true}, Mode::active};
    const auto bytes = MUST(serialize(state));
    CHECK(MUST(deserialize<Save>(bytes)) == state);
    CHECK(MUST(serialize(MUST(deserialize<Save>(bytes)))) == bytes);
    const Wide many{"type", "abc", {{1, 2, 3}, {4, 5, 6}},
                    1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, Private{7, "level"}};
    CHECK(MUST(deserialize<Wide>(MUST(serialize(many)))) == many);
    using Tuple = std::tuple<std::pair<bool, double>, std::array<char, 0>, std::tuple<>>;
    const Tuple tuple{{true, 2.5}, {}, {}};
    CHECK(MUST(deserialize<Tuple>(MUST(serialize(tuple)))) == tuple);
    using Inventory = std::unordered_map<std::string, std::set<int>>;
    const Inventory inventory{{"food", {2, 4}}, {"books", {5, 6, 8}}};
    CHECK(MUST(deserialize<Inventory>(MUST(serialize(inventory)))) == inventory);
    const std::unordered_set<std::string> flags{"map", "compass"};
    CHECK(MUST(deserialize<std::unordered_set<std::string>>(MUST(serialize(flags)))) == flags);
    for (std::size_t n = 0; n < bytes.size(); ++n)
        CHECK_ERROR(deserialize<Save>(std::string_view(bytes).substr(0, n)));
    CHECK_ERROR(deserialize<Save>(bytes + 'x'));
}

struct NamedAtRuntime {
    static inline std::string_view type = "Version A";
    unsigned field;
};

void archiveHeaders() {
    CHECK(binary::archiveHeader<Save>() == binary::header<Save>());
    auto data = MUST(serialize(NamedAtRuntime{17}));
    CHECK(MUST(deserialize<NamedAtRuntime>(data)).field == 17);
    NamedAtRuntime::type = "Version B";
    CHECK_ERROR(deserialize<NamedAtRuntime>(data));
    CHECK(data != MUST(serialize(NamedAtRuntime{17})));
    NamedAtRuntime::type = "Version A";
}

void scalarLayout() {
    struct Padded { std::uint8_t a; std::uint32_t b; };
    Padded first, second;
    std::memset(&first, 0, sizeof(first));
    std::memset(&second, 0xff, sizeof(second));
    first.a = second.a = 0x55;
    first.b = second.b = 0x12345678;
    const auto bytes = MUST(serialize(first));
    CHECK(bytes == MUST(serialize(second)));
    CHECK(bytes.ends_with("\x55\x78\x56\x34\x12"));
    CHECK(MUST(deserialize<Padded>(bytes)).b == first.b);
    CHECK(MUST(serialize(1.f)).ends_with(std::string_view("\x00\x00\x80\x3f", 4)));
}

struct V1 { static constexpr auto type = "Position.1"; float x; };
struct V2 { static constexpr auto type = "Position.2"; float x; };

void wrongShape() {
    CHECK_ERROR(deserialize<V2>(MUST(serialize(V1{1.f}))));
    CHECK_ERROR(deserialize<float>(MUST(serialize(std::uint32_t{1}))));
    CHECK_ERROR(deserialize<std::uint16_t>(MUST(serialize(Mode::active))));
    CHECK_ERROR(deserialize<std::optional<int>>(MUST(serialize(std::optional<float>{}))));
    CHECK_ERROR(deserialize<std::vector<int>>(MUST(serialize(std::vector<unsigned>{}))));
    CHECK_ERROR(deserialize<std::array<char, 2>>(MUST(serialize(std::array<char, 3>{}))));
}

void malformed() {
    const std::array<std::int16_t, 3> signedValues{-2, 0, 0x1234};
    binary::Writer block;
    MUST(binary::transfer(block, signedValues));
    CHECK(block.bytes == std::string("\xfe\xff\x00\x00\x34\x12", 6));
    CHECK(MUST(deserialize<std::array<std::int16_t, 3>>(MUST(serialize(signedValues)))) == signedValues);
    binary::Writer list;
    const std::vector<std::uint32_t> listValues{0x12345678, 0xfedcba98};
    MUST(binary::transfer(list, listValues));
    CHECK(list.bytes == std::string("\x02\x00\x00\x00\x78\x56\x34\x12\x98\xba\xdc\xfe", 12));
    binary::Writer restricted;
    restricted.limits.elements = 1;
    CHECK_ERROR(binary::transfer(restricted, listValues));
    static_assert(!binary::integerBlock<bool> && !binary::integerBlock<float>);
    using Values = std::vector<std::uint32_t>;
    Values values{1, 2, 3, 4};
    auto payload = MUST(serialize(values));
    CHECK(MUST(deserialize<Values>(payload)) == values);
    CHECK(*MUST(deserializeShared<Values>(payload)) == values);
    payload.pop_back();
    CHECK_ERROR(deserialize<Values>(payload));
    CHECK_ERROR(deserializeShared<Values>(payload));
    binary::Reader truncated{"abcd"};
    Values target;
    CHECK_ERROR(binary::readItems(truncated, target, 4));
    CHECK(target.capacity() == 0 && truncated.bytes == "abcd");

    auto flag = MUST(serialize(true));
    flag.back() = 2;
    CHECK_ERROR(deserialize<bool>(flag));

    binary::Reader pairBytes{"\x02z"};
    std::pair<bool, char> pair{};
    const auto status = binary::transfer(pairBytes, pair);
    CHECK(!status && !status.error().empty());
    CHECK(pairBytes.bytes == "z");
    CHECK_ERROR(pairBytes.take(2));
    CHECK(MUST(pairBytes.take(1)) == "z");

    auto size = MUST(serialize(std::string{}));
    size.replace(size.size() - 4, 4, 4, static_cast<char>(0xff));
    CHECK_ERROR(deserialize<std::string>(size));
    struct Empty {};
    auto empty = MUST(serialize(std::vector<Empty>(3)));
    CHECK(MUST(deserialize<std::vector<Empty>>(empty)).size() == 3);
    empty.pop_back();
    CHECK_ERROR(deserialize<std::vector<Empty>>(empty));
    using Map = std::map<char, char>;
    auto duplicate = MUST(serialize(Map{{'a', '1'}, {'b', '2'}}));
    duplicate[duplicate.size() - 2] = 'a';
    CHECK_ERROR(deserialize<Map>(duplicate));
    auto repeated = MUST(serialize(std::set<char>{'a', 'b'}));
    repeated.back() = 'a';
    CHECK_ERROR(deserialize<std::set<char>>(repeated));
    CHECK_ERROR(serialize(std::vector<char>(1'000'001)));
}

}

int main() {
    roundTrips();
#if ALPHA_HAS_STATIC_REFLECTION
    reflectedRecords();
#endif
    scalarLayout();
    archiveHeaders();
    wrongShape();
    malformed();
}
