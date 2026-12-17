#include "game_api/runtime_checks.hpp"

#include <Alpha/Engine/GameMaterial.hpp>

int main(int argc, char** argv) {
    using namespace Alpha::Engine;
    CHECK(argc == 2);
    const std::filesystem::path root = "runtime-atlas";
    std::error_code error;
    std::filesystem::create_directories(root, error);
    CHECK(!error);
    CHECK(std::filesystem::copy_file(argv[1], root / "GAME.PAK",
                                     std::filesystem::copy_options::overwrite_existing, error));
    auto game = MUST(Runtime::create({.workers = 2, .assetRoot = root, .headless = true}));
    checkRuntime(game);
    using Atlas = GameMaterial<512, 6>;
    constexpr auto key = "materials/glider.amaterial";
    auto* material = MUST(game.useAtlas<Atlas>(key));
    CHECK(material->texture().valid());
    CHECK(std::filesystem::remove(root / "GAME.PAK", error));
    CHECK(MUST(game.useAtlas<Atlas>(key)) == material);
    MUST(game.tick(0));
    MUST(game.resources().unload(key));
    CHECK_ERROR(game.tick(0));
    CHECK_ERROR(game.jobs().submit([&] { return game.shutdown(); }).get());
    MUST(game.shutdown());
    MUST(game.shutdown());
    CHECK(game.shouldQuit());
    CHECK_ERROR(game.tick(0));
    CHECK_ERROR(game.createObject("late"));
}
