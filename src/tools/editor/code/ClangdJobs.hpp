#pragma once

#include "../core/HostResources.hpp"
#include <algorithm>
#include <charconv>
#include <string_view>

namespace Editor {
// Keep at least half of the CPU capacity for the editor and other development tools.
// Each additional worker needs 4 GiB of headroom, including space for a concurrent build.
constexpr unsigned automaticClangdJobs(HostResources host) {
    const auto byMemory = 1 + host.availableMiB / 4096;
    const auto byCpu = host.processors / 2;
    return static_cast<unsigned>(std::clamp<std::uint64_t>(std::min<std::uint64_t>(byCpu, byMemory), 1, 6));
}

inline unsigned clangdJobs(std::string_view setting) {
    if (setting.empty() || setting == "auto" || setting == "0")
        return automaticClangdJobs(HostResources::current());
    unsigned jobs{};
    const auto* end = setting.data() + setting.size();
    const auto [next, error] = std::from_chars(setting.data(), end, jobs);
    return error == std::errc{} && next == end && jobs >= 1 && jobs <= 32 ? jobs : 1;
}
}
