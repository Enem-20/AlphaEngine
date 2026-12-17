#include <Alpha/Engine/GameAssets.hpp>
#include <psxcd.h>

namespace Alpha::Engine {

const char* GameAssets::defaultArchive() noexcept { return "GAME.PAK"; }

Result<unsigned> GameAssets::mount(const char* archive) {
    if (std::strlen(archive) > 12) return fail("Invalid CD archive name");
    static bool initialized = false;
    if (!initialized) {
        if (!CdInit()) return fail("CD drive unavailable");
        initialized = true;
    }
    char path[14] = "\\";
    std::strcat(path, archive);
    CdlFILE file;
    if (!CdSearchFile(&file, path) || file.size <= 0) return fail("Asset archive missing from CD");
    firstSector_ = CdPosToInt(&file.pos);
    return static_cast<unsigned>(file.size);
}

bool GameAssets::fetch(unsigned first, unsigned count, unsigned char* out) {
    CdlLOC position;
    CdIntToPos(firstSector_ + first, &position);
    if (!CdControl(CdlSetloc, &position, nullptr)) return false;
    if (!CdReadRetry(count, reinterpret_cast<std::uint32_t*>(out), CdlModeSpeed, 3)) return false;
    return CdReadSync(0, nullptr) == 0;
}

void GameAssets::unmount() { firstSector_ = 0; }

}
