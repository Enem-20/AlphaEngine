#pragma once

namespace Alpha::Engine {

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
    static constexpr unsigned streamBytes = dynamic ? 64 * 1024 * 1024 : 32 * 1024;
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
