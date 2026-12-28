#pragma once

#include <cstdint>

namespace Editor {
// Snapshot taken when scheduling a tool. Zero denotes an unknown or exhausted resource.
struct HostResources {
    unsigned processors{};
    std::uint64_t availableMiB{};

    static HostResources current();
};
}
