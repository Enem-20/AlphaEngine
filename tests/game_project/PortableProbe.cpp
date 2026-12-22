#include <Alpha/Engine/Game.hpp>
#include <algorithm>
#include <array>
#include <expected>
#include <filesystem>
#include <meta>
#include <span>
#include <optional>
#include <string_view>
namespace {
using namespace Alpha::Engine;
static_assert(!GameLimits::dynamic && GameLimits::objects == 16 && GameLimits::drawCommands == 255);
static_assert(GameLimits::objectNameBytes == 24 && GameLimits::luaInstances == 1);
static_assert(sizeof(GameFrame) >= 255 * sizeof(DrawCommand));
static_assert(sizeof(GameResources<>) >= GameLimits::resourceBytes);
static_assert(GameLua::capacity() == GameLimits::luaBytes);
static_assert(GameArchive::schema<unsigned>() != 0);
static_assert(std::is_same_v<decltype(std::declval<Runtime&>().jobs()), GameJobs&>);
class Metadata {
    int value = 19;
};
constexpr auto fields = std::define_static_array(
    std::meta::nonstatic_data_members_of(^^Metadata, std::meta::access_context::unchecked()));
static_assert(std::meta::identifier_of(fields[0]) == "value" && Metadata{}.[:fields[0]:] == 19);
consteval std::optional<int> best(std::span<int> input, std::string_view name) {
    if (input.empty() || name.empty()) return std::nullopt;
    std::ranges::sort(input);
    return input.back();
}
static_assert([] consteval {
    std::array<int, 3> values{3, 7, 2};
    Alpha::Engine::Result<int> score = *best(values, "score");
    return *score == 7 && !best({}, "score");
}());
const char* volatile marker;
struct Probe {
    Probe() noexcept {
        auto file = std::filesystem::path("materials") / "glider.amaterial";
        if (file.stem() == "glider") marker = "portable_cpp_discovery";
    }
} probe;
}
