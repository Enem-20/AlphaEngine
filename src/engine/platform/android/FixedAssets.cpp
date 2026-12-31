#include "FixedAssets.hpp"
#include <Alpha/Engine/GameAssets.hpp>
#include <Alpha/Engine/detail/ArchiveStartup.hpp>
#include <Alpha/Engine/detail/DiscTransfer.hpp>
#include <cstring>

namespace Alpha::Engine {
namespace {
constexpr unsigned sectorSize = detail::DiscReadWindow::sectorBytes;
const unsigned char* data{};
unsigned length{};

bool copySectors(unsigned first, unsigned count, unsigned char* out) noexcept {
    const auto total = length / sectorSize;
    if (!data || !out || !count || first >= total || count > total - first) return false;
    std::memcpy(out, data + first * sectorSize, count * sectorSize);
    return true;
}
}

void Android::setArchive(const unsigned char* bytes, unsigned size) noexcept {
    data = bytes;
    length = bytes ? size : 0;
}

const char* GameAssets::defaultArchive() noexcept {
#if defined(ALPHA_GAME_PACK)
    return ALPHA_GAME_PACK;
#else
    return "GAME.PAK";
#endif
}

GameAssets::Mount GameAssets::mount(const char* name, bool buffered) {
    static_assert(sectorSize == sectorBytes);
    if (std::strcmp(name, defaultArchive())) return {0, "Unknown asset archive"};
    if (!length || length % sectorSize) return {0, "Missing or incomplete APK asset archive"};
    // Keep the verified index sectors between lookups. A full arena falls
    // back to the regular single-sector cache.
    if (buffered) window_ = detail::DiscDirectory::allocate(length);
    return {length};
}

bool GameAssets::fetch(unsigned first, unsigned count, unsigned char* out) {
    return copySectors(first, count, out);
}

const unsigned char* GameAssets::bufferedSector(unsigned sector) {
    return window_->read(sector, copySectors, validSector);
}

bool GameAssets::discardReadBuffer() {
    if (!window_) return false;
    detail::resourceArena().release(window_);
    window_ = nullptr;
    return true;
}

void GameAssets::unmount() { discardReadBuffer(); }

// Mapped sectors are immediately available to the fixed scene loader.
detail::ArchiveStartup::ArchiveStartup(bool) noexcept : pending_(false) {}
detail::ArchiveStartup::~ArchiveStartup() = default;

bool detail::DiscTransfer::begin(unsigned first, unsigned count, unsigned char* target) {
    return copySectors(first, count, target);
}

void detail::DiscTransfer::drain() {
    if (active_) active_->state_ = 0;
    active_ = nullptr;
}

Result<bool> detail::DiscTransfer::poll() {
    wait();
    return true;
}
}
