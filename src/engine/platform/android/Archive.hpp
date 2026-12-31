#pragma once

namespace Alpha::Engine::Android {
// The caller owns the uncompressed APK mapping until all streams are closed.
void setArchive(const unsigned char* bytes, unsigned size) noexcept;
}
