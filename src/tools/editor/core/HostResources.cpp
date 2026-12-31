#include "HostResources.hpp"

#include <algorithm>
#include <bit>
#include <limits>
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#include <sched.h>
#include <string>
#endif

namespace Editor {
namespace {
constexpr std::uint64_t MiB = 1024 * 1024;

#if defined(__linux__)
std::uint64_t availableMemory() {
    Alpha::IO::InputFile info("/proc/meminfo");
    std::string key;
    while (info >> key) {
        if (key == "MemAvailable:") {
            std::uint64_t kib{};
            if (info >> kib) return kib / 1024;
            break;
        }
        info.ignore(std::numeric_limits<std::size_t>::max(), '\n');
    }
    return 0;
}

void applyCgroup(HostResources& resources, const std::filesystem::path& directory) {
    // Numeric extraction skips absent controllers and the literal "max".
    std::uint64_t quota{}, period{};
    if (Alpha::IO::InputFile(directory / "cpu.max") >> quota >> period && period)
        resources.processors = std::min<std::uint64_t>(resources.processors, quota / period);

    auto limit = std::numeric_limits<std::uint64_t>::max();
    for (auto name : {"memory.max", "memory.high"}) {
        std::uint64_t bytes{};
        if (Alpha::IO::InputFile(directory / name) >> bytes) limit = std::min(limit, bytes);
    }
    if (limit == std::numeric_limits<std::uint64_t>::max()) return;
    std::uint64_t used{};
    if (Alpha::IO::InputFile(directory / "memory.current") >> used)
        resources.availableMiB = std::min(resources.availableMiB, (limit - std::min(limit, used)) / MiB);
    else
        resources.availableMiB = 0;
}

void applyCgroupHierarchy(HostResources& resources) {
    const std::filesystem::path root("/sys/fs/cgroup");
    Alpha::IO::InputFile groups("/proc/self/cgroup");
    std::string line;
    while (Alpha::IO::getline(groups, line)) {
        if (!line.starts_with("0::/")) continue;
        auto relative = std::filesystem::path(line.substr(3)).lexically_normal().relative_path();
        // Each ancestor can have a tighter quota or less remaining headroom.
        while (!relative.empty()) {
            applyCgroup(resources, root / relative);
            relative = relative.parent_path();
        }
        applyCgroup(resources, root);
        break;
    }
}
#endif
}

HostResources HostResources::current() {
    HostResources resources;
#if defined(_WIN32)
    DWORD_PTR allowed{}, system{};
    if (GetProcessAffinityMask(GetCurrentProcess(), &allowed, &system))
        resources.processors = std::popcount(allowed);
    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    if (GlobalMemoryStatusEx(&memory))
        resources.availableMiB = std::min(memory.ullAvailPhys, memory.ullAvailPageFile) / MiB;
#elif defined(__linux__)
    cpu_set_t allowed{};
    if (sched_getaffinity(0, sizeof(allowed), &allowed) == 0)
        resources.processors = CPU_COUNT(&allowed);
    resources.availableMiB = availableMemory();
    applyCgroupHierarchy(resources);
#endif
    return resources;
}
}
