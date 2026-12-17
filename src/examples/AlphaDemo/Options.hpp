#pragma once

#include <Alpha/Engine/Launch.hpp>

namespace Demo {
using namespace Alpha::Engine;

struct Options {
#if ALPHA_DEMO_CPP_MOVE
    static constexpr bool defaultLuaMove = false;
#else
    static constexpr bool defaultLuaMove = Game::hasLua;
#endif
    std::filesystem::path load, save;
    unsigned windows = 1;
    std::optional<bool> fxaa;
    std::optional<bool> luaMove;
    bool models{}, shadows{}, luaMaterial{}, waves{}, ui{};

    Status operator()(std::string_view flag, int& index, int argc, char** argv) {
        if (flag == "--waves") waves = true;
        else if (flag == "--ui") {
            if (!Game::hasUI) return fail("--ui requires AlphaUI");
            ui = waves = true;
        } else if (flag == "--3d") models = true;
        else if (flag == "--shadows") models = shadows = true;
        else if (flag == "--lua-material") {
            if (!Game::hasLua || !ALPHA_HAS_STATIC_REFLECTION)
                return fail("--lua-material requires Lua and C++26 reflection");
            models = shadows = luaMaterial = true;
        } else if (flag == "--windows" || flag == "--fxaa" || flag == "--save" || flag == "--load" || flag == "--move") {
            if (++index >= argc || !*argv[index] || std::string_view(argv[index]).starts_with("--"))
                return fail(std::string(flag) + " requires a value");
            const std::string_view value = argv[index];
            if (flag == "--move") {
                if (value != "cpp" && value != "lua") return fail("--move expects cpp or lua");
                if (value == "lua" && !Game::hasLua) return fail("--move lua requires Lua");
                luaMove = value == "lua";
            } else if (flag == "--windows") {
                auto count = Game::positiveCount(value, flag);
                if (!count) return fail(std::move(count).error());
                windows = *count;
            } else if (flag == "--fxaa") {
                if (value != "on" && value != "off") return fail("--fxaa expects on or off");
                fxaa = value == "on";
            } else if (flag == "--load") load = argv[index];
            else save = argv[index];
        } else return fail("Unknown option " + std::string(flag));
        if (waves && models) return fail("--waves selects a separate scene from --3d, --shadows and --lua-material");
        if (luaMove && (waves || models || !load.empty())) return fail("--move requires a new rings scene");
        return {};
    }
};

}
