#pragma once

#include <Alpha/Engine/GameAssets.hpp>
#include <Alpha/Engine/GameSlot.hpp>

namespace Alpha::Engine {

struct GameFiles {
    GameAssets assets;
    [[no_unique_address]] GameSlot saves;

    [[nodiscard]] Status open(const char* archive = GameAssets::defaultArchive()) { return assets.open(archive); }
    void close() { assets.close(); }
};

}
