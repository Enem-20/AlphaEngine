#include <Alpha/Engine/detail/GameArenas.hpp>
#include <stdlib.h>

namespace Alpha::Engine::detail {
namespace {
GameArenas reserveArenas() noexcept {
    constexpr unsigned stack = 128 * 1024;
    constexpr unsigned sdk = 32 * 1024;
    HeapUsage usage{};
    GetHeapUsage(&usage);
    if (usage.stack <= stack + sdk) return {nullptr, 0};
    const unsigned bytes = (usage.stack - stack - sdk) & ~15u;
    return {::malloc(bytes), bytes};
}
}

GameArenas& gameArenas() noexcept {
    static GameArenas arenas = reserveArenas();
    return arenas;
}
}
