#pragma once

#include <Alpha/Engine/Module.hpp>
#include <array>

struct Water {
    Alpha::Engine::AssetRef<Alpha::Engine::Texture> foam{"tile.bmp"};
    double strength = .125;
    int layer = -2;
    std::array<float, 4> maskColor{1, .5f, .25f, 1};
    std::array<float, 4> ambient{.2f, .3f, .4f, 1};
    std::array<float, 4> highlight{.8f, .7f, .6f, 1};
    std::string mapA{"tile.bmp"}, mapB{"tile.bmp"}, mapC{"tile.bmp"}, mapD{"tile.bmp"};
};

class Wind {
public:
    static constexpr auto type = "Test.Wind.v1";
    bool shine = true;
    Alpha::Engine::Vec3 colorGain{1, 2, 3};
    std::array<float, 2> drift{.5f, .25f};
};

class Lake {
public:
    static constexpr auto type = "Test.Lake.v1";
    static constexpr auto shader = "fields.slang";
    static constexpr auto blend = "additive";
    static constexpr std::string_view filter = "nearest";
    static constexpr char texture[] = "tile.bmp";

    Alpha::Engine::AssetRef<Alpha::Engine::Texture> foam{"tile.bmp"};
    std::string mapA{"tile.bmp"};
    float strength = .625f;
    int layer = -7;
    bool shine = true;
    Alpha::Engine::Vec3 colorGain{1, 2, 3};
    std::array<float, 2> drift{.5f, .25f};
    std::array<float, 4> maskColor{1, .5f, .25f, 1};
};
