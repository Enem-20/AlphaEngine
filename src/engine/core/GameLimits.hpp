#pragma once

namespace Alpha::Engine {

struct WorldLimits {
    unsigned streamBytes, worldStateBytes;
    unsigned worldSlots{4}, worldReads{1};
    static constexpr unsigned maxSlots = 64;
};
inline constexpr WorldLimits desktopWorldLimits{64 * 1024 * 1024, 64 * 1024 * 1024};
inline constexpr WorldLimits ps1WorldLimits{32 * 1024, 96 * 1024};

namespace detail {
struct DefaultGameLimits {
#if ALPHA_PS1
    static constexpr bool dynamic = false;
#else
    static constexpr bool dynamic = true;
#endif
    static constexpr unsigned objects = 128;
    static constexpr unsigned componentBytes = 65536;
    static constexpr unsigned objectNameBytes = 32;
    static constexpr unsigned scriptArgumentBytes = 32;
    static constexpr unsigned widgets = 32;
    static constexpr unsigned vertices = 256;
    static constexpr unsigned triangles = 256;
    static constexpr unsigned drawCommands = 256;
    static constexpr unsigned luaBytes = 65536;
    static constexpr unsigned luaInstances = 2;
    static constexpr unsigned resources = 32;
    static constexpr unsigned resourceBytes = 16384;
    static constexpr auto world = dynamic ? desktopWorldLimits : ps1WorldLimits;
    static constexpr unsigned streamBytes = world.streamBytes;
    static constexpr unsigned worldStateBytes = world.worldStateBytes;
    static constexpr unsigned worldSlots = world.worldSlots;
    static constexpr unsigned worldReads = world.worldReads;
};
}

#if __has_include(<Alpha/Engine/detail/GameBudget.inc>)
struct GameLimits {
#include <Alpha/Engine/detail/GameBudget.inc>
};
#else
using GameLimits = detail::DefaultGameLimits;
#endif

}
