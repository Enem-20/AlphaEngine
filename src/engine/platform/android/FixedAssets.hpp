#pragma once

namespace Alpha::Engine::Android {

// The fixed runtime borrows one read-only APK asset. Keep the mapping alive
// until all sessions have closed, then clear it with setArchive(nullptr, 0).
void setArchive(const unsigned char* bytes, unsigned size) noexcept;

}
