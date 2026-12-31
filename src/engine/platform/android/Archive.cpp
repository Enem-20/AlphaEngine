#include "Archive.hpp"
#include <Alpha/Engine/GameAssets.hpp>

namespace Alpha::Engine {
namespace {
const unsigned char* mapping{};
unsigned length{};
}

void Android::setArchive(const unsigned char* bytes, unsigned size) noexcept {
    mapping = bytes;
    length = size;
}

const char* GameAssets::defaultArchive() noexcept { return ALPHA_GAME_PACK; }
bool GameAssets::discardReadBuffer() { return false; }

GameAssets::Mount GameAssets::mount(const char* archive, bool) {
    if (!mapping || !length || std::strcmp(archive, defaultArchive()))
        return {0, "Missing APK asset archive"};
    file_ = const_cast<unsigned char*>(mapping);
    return {length};
}

bool GameAssets::fetch(unsigned first, unsigned count, unsigned char* out) {
    const auto sectors = length / sectorBytes;
    if (!file_ || file_ != mapping || first > sectors || count > sectors - first) return false;
    std::memcpy(out, mapping + first * sectorBytes, count * sectorBytes);
    return true;
}

void GameAssets::unmount() { file_ = nullptr; }
}
