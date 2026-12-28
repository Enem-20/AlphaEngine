#include <Alpha/Engine/GameAssets.hpp>
#include <Alpha/Engine/detail/ArchiveStartup.hpp>
#include <Alpha/Engine/detail/DiscTransfer.hpp>
#include <psxcd.h>

namespace Alpha::Engine {

using detail::DiscLocation;

extern "C" {
[[gnu::used]] volatile const DiscLocation alpha_ps1_archive{~0u, ~0u, ~0u};
}

namespace {
using Window = detail::DiscReadWindow;

DiscLocation location() {
    return {alpha_ps1_archive.sector, alpha_ps1_archive.bytes, alpha_ps1_archive.headerCrc};
}

detail::DiscDirectory directory;
bool initialized{};
bool ready() {
    if (!initialized) initialized = CdInit();
    return initialized;
}

bool positionDrive(unsigned sector) {
    CdlLOC position;
    CdIntToPos(sector, &position);
    return CdControl(CdlSetloc, &position, nullptr);
}

bool prefetch() {
    const auto disc = location();
    if (initialized || !disc.valid() || !ready()) return false;
    return directory.begin(disc.bytes, [&](unsigned count, unsigned char* out) {
        return positionDrive(disc.sector) && CdRead(count, reinterpret_cast<std::uint32_t*>(out), CdlModeSpeed);
    });
}

Window* finishDirectory(bool use) {
    return directory.finish(use, [] { return CdReadSync(0, nullptr) == 0; });
}
}

void detail::DiscTransfer::drain() {
    if (!streaming_ || !active_) return;
    active_->state_ = CdReadSync(0, nullptr);
    active_ = nullptr;
}

bool detail::DiscTransfer::begin(unsigned sector, unsigned count, unsigned char* target) {
    return count && target && !(reinterpret_cast<std::uintptr_t>(target) & 3) &&
           positionDrive(sector) && CdReadRetry(count, reinterpret_cast<std::uint32_t*>(target), CdlModeSpeed, 3);
}

Result<bool> detail::DiscTransfer::poll() {
    if (active_ == this) {
        state_ = CdReadSync(1, nullptr);
        if (state_ > 0) return false;
        active_ = nullptr;
    }
    if (state_ < 0) return fail("Region transfer failed");
    return true;
}

detail::ArchiveStartup::ArchiveStartup(bool enabled) noexcept : pending_(enabled && prefetch()) {}
detail::ArchiveStartup::~ArchiveStartup() {
    if (pending_) finishDirectory(false);
}

const char* GameAssets::defaultArchive() noexcept { return "GAME.PAK"; }

GameAssets::Mount GameAssets::mount(const char* archive, bool buffered) {
    static_assert(sectorBytes == Window::sectorBytes);
    if (std::strlen(archive) > 12) return {0, "Invalid CD archive name"};
    if (!ready()) return {0, "CD drive unavailable"};
    const auto disc = location();
    const bool direct = disc.valid() && !std::strcmp(archive, defaultArchive());
    window_ = finishDirectory(direct && buffered);
    if (direct) {
        firstSector_ = disc.sector;
        if (buffered && !window_) window_ = directory.allocate(disc.bytes);
        const auto* header = cache(0);
        if (header && word(header + payload) == disc.headerCrc) return {disc.bytes};
        unmount();
        cached_ = ~0u;
    }
    char path[14] = "\\";
    std::strcat(path, archive);
    CdlFILE file;
    detail::DiscTransfer::drain();
    if (!CdSearchFile(&file, path) || file.size <= 0) return {0, "Asset archive missing from CD"};
    firstSector_ = CdPosToInt(&file.pos);
    if (buffered) window_ = directory.allocate(file.size);
    return {static_cast<unsigned>(file.size)};
}

bool GameAssets::fetch(unsigned first, unsigned count, unsigned char* out) {
    detail::DiscTransfer::drain();
    if (!positionDrive(firstSector_ + first)) return false;
    if (!CdReadRetry(count, reinterpret_cast<std::uint32_t*>(out), CdlModeSpeed, 3)) return false;
    return CdReadSync(0, nullptr) == 0;
}

const unsigned char* GameAssets::bufferedSector(unsigned sector) {
    return window_->read(sector, [this](unsigned first, unsigned count, unsigned char* out) {
        return fetch(first, count, out);
    }, validSector);
}

bool GameAssets::discardReadBuffer() {
    if (!window_) return false;
    detail::resourceArena().release(window_);
    window_ = nullptr;
    return true;
}

void GameAssets::unmount() {
    discardReadBuffer();
    firstSector_ = 0;
}

}
