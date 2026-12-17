#include <Alpha/Engine/FixedArchive.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <expected>
#include <format>
#include <map>
#include <memory>
#include <memory_resource>
#include <meta>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace {
struct Stats { int health, score; };
class Player {
    int health = 20;
    [[=Alpha::Engine::transient]] int* runtime{};
public:
    static constexpr auto type = "Player.v1";
};
struct OldPlayer {
    static constexpr auto type = "Player.v1";
    int health{};
};
static_assert(ALPHA_HAS_STATIC_REFLECTION);
static_assert(std::meta::nonstatic_data_members_of(^^Player, std::meta::access_context::unchecked()).size() == 2);
static constexpr auto saved = Alpha::Engine::binary::storedMembers<Player>();
static_assert(saved.size() == 1 && std::meta::is_private(saved[0]));
static_assert(std::string_view(std::define_static_string(std::meta::identifier_of(saved[0]))) == "health");
static_assert(Player{}.[:saved[0]:] == 20);
static_assert(Alpha::Engine::fixedSchema<Player>() == Alpha::Engine::fixedSchema<OldPlayer>());
static_assert(std::vector<int>{3, 5}.back() == 5);
static_assert(std::string("freestanding C++26 on PlayStation").size() == 33);
consteval int sum(Stats value) {
    static constexpr auto fields = std::define_static_array(
        std::meta::nonstatic_data_members_of(^^Stats, std::meta::access_context::unprivileged()));
    int total = 0;
    template for (constexpr auto field : fields) total += value.[:field:];
    return total;
}
static_assert(sum({4, 10}) == 14);
static_assert(Alpha::Engine::fixedSchema<Stats>() != 0);

#if __cpp_structured_bindings >= 202411L
template<class T> consteval int sumMembers(T value) {
    const auto [...members] = value;
    return (members + ...);
}
static_assert(sumMembers(Stats{4, 10}) == sum({4, 10}));
#endif

static_assert(std::is_same_v<Alpha::Engine::Result<Stats>, std::expected<Stats, std::string>>);
static_assert(std::is_same_v<Alpha::Engine::Status, std::expected<void, std::string>>);
constexpr Alpha::Engine::Result<Stats> player(int health) {
    if (health < 0) return Alpha::Engine::fail("Invalid health");
    return Stats{health, 10};
}
static_assert(player(4)->health == 4);
static_assert(!player(-1) && player(-1).error()[0] == 'I');

consteval std::optional<int> highest(std::string_view field, std::span<Stats> players) {
    if (field != "score" || players.empty()) return std::nullopt;
    std::ranges::sort(players, {}, &Stats::score);
    return players.back().score;
}
static_assert([] consteval {
    std::array players{Stats{1, 4}, Stats{2, 10}, Stats{3, 8}};
    return !highest("score", {}) && !highest("unknown", players) &&
           highest("score", players) == 10 && players[1].score == 8;
}());

using namespace std::chrono_literals;
static_assert(std::chrono::duration_cast<std::chrono::milliseconds>(2s + 16ms).count() == 2016);
static_assert([] consteval {
    char digits[4]{};
    auto encoded = std::to_chars(digits, digits + 4, 65535, 16);
    int value = 0;
    auto decoded = std::from_chars(digits, encoded.ptr, value, 16);
    return encoded.ec == std::errc{} && encoded.ptr == digits + 4 &&
           decoded.ec == std::errc{} && decoded.ptr == encoded.ptr && value == 65535 &&
           std::to_chars(digits, digits + 3, value, 16).ec == std::errc::value_too_large;
}());
static_assert([] consteval {
    auto values = std::views::iota(2, 5) | std::views::transform([](int x) { return x * x; })
        | std::ranges::to<std::vector>();
    return values.size() == 3 && values.front() == 4 && values.back() == 16;
}());
static_assert(std::formattable<int, char> && std::formattable<std::array<int, 2>, char>);
static_assert(!std::formattable<double, char>);

[[maybe_unused]] bool leaderboard(int score) {
    std::byte data[1024];
    std::pmr::monotonic_buffer_resource arena(data, sizeof(data), std::pmr::null_memory_resource());
    std::pmr::map<int, std::pmr::string> names(&arena);
    std::pmr::unordered_map<std::string_view, int> scores(&arena);
    names.try_emplace(1, "Ada");
    scores.insert_or_assign(names.at(1), score);
    auto best = std::make_unique<Stats>(1, scores.at("Ada"));
    char text[32];
    auto line = std::format_to_n(text, sizeof(text), "{}: {}", names.at(1), best->score);
    return std::string_view(text, line.out - text) == std::format("Ada: {}", score);
}
}
