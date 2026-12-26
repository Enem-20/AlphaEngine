#include "game_api/runtime_checks.hpp"

#include <Alpha/Engine/GameMaterial.hpp>
#include <Alpha/Engine/detail/StaticModules.hpp>

namespace {
using namespace Alpha::Engine;

struct StaticHost {
    using ObjectId = unsigned;
    struct Configuration {};
    struct SettingsData {};

    static Result<StaticHost> create(Configuration, const char*) { return StaticHost{}; }
    const StaticHost& device() const { return *this; }
    detail::StaticModules modules() const { return detail::StaticModules(false); }
};

static_assert(detail::ModuleCatalog<StaticHost>);
static_assert(!detail::SceneTransactions<StaticHost>);
struct PartialScene {
    struct CreationScope {};
    PartialScene& scene();
};
static_assert(!detail::SceneTransactions<PartialScene>);
static_assert(detail::SceneTransactions<detail::RuntimeServices>);
static_assert(!detail::LoadsModules<StaticHost> && !detail::LoadsBuiltins<StaticHost> && !detail::UnloadsModules<StaticHost>);
static_assert(detail::ModuleCatalog<detail::RuntimeServices> && detail::LoadsModules<detail::RuntimeServices>);

void checkStaticModules() {
    auto game = MUST(api::Runtime<StaticHost>::create());
    CHECK(MUST(game.hasModule("AlphaRenderer")));
    CHECK(!MUST(game.hasModule("AlphaPortableLua")));
    CHECK_ERROR(game.loadBuiltin(nullptr));
    CHECK_ERROR(game.loadModule("optional"));
    CHECK_ERROR(game.unloadModule("AlphaRenderer"));
    CHECK_ERROR(game.watchDirectory("."));
    CHECK_ERROR(game.watchModules());
    CHECK_ERROR(game.enableLuaHints("."));
}
}

int main(int argc, char** argv) {
    using namespace Alpha::Engine;
    checkStaticModules();
    CHECK(argc == 2);
    const std::filesystem::path root = "runtime-atlas";
    std::error_code error;
    std::filesystem::create_directories(root, error);
    CHECK(!error);
    CHECK(std::filesystem::copy_file(argv[1], root / "GAME.PAK",
                                     std::filesystem::copy_options::overwrite_existing, error));
    auto game = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
    checkRuntime(game);
    MUST(game.loadBuiltin([]() noexcept -> const Module* {
        static constexpr PresentationFeatures features{.nativeGeometry = true};
        static const Module renderer{
            .name = "FixedRenderer",
            .graphicsInfo = [](void*) noexcept { return GraphicsInfo{GraphicsBackend::OpenGL}; },
            .services = exportServices<features>,
        };
        return &renderer;
    }));
    const auto caps = MUST(game.capabilities());
    CHECK(caps.nativeGeometry && !caps.programmableShaders && !caps.multipleWindows);
    MUST(game.unloadModule("FixedRenderer"));
    CHECK(!MUST(game.capabilities()).nativeGeometry);
    using Atlas = GameMaterial<512, 6>;
    constexpr auto key = "materials/glider.amaterial";
    auto* material = MUST(game.useAtlas<Atlas>(key));
    CHECK(material->texture().valid());
    CHECK(std::filesystem::remove(root / "GAME.PAK", error));
    CHECK(MUST(game.useAtlas<Atlas>(key)) == material);
    MUST(game.tick(0));
    MUST(game.resources().unload(key));
    CHECK_ERROR(game.tick(0));
    checkShutdown(game);
}
