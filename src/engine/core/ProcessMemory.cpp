#include <Alpha/Engine/FrameProfiler.hpp>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef PSAPI_VERSION
#define PSAPI_VERSION 2
#endif
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#ifdef __linux__
#include <charconv>
#include <fcntl.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#endif
#endif

namespace Alpha::Engine {
ProcessMemory processMemory() noexcept {
    ProcessMemory result;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    if (GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters)))
        result = {counters.WorkingSetSize, counters.PeakWorkingSetSize};
#else
    rusage usage{};
    if (!getrusage(RUSAGE_SELF, &usage)) {
#ifdef __APPLE__
        result.peak = usage.ru_maxrss;
#else
        result.peak = std::uint64_t(usage.ru_maxrss) * 1024;
#endif
    }
#ifdef __linux__
    // statm reports resident pages in its second column. Avoid stdio buffers in the sampler.
    const auto fd = open("/proc/self/statm", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        char buffer[128];
        const auto count = read(fd, buffer, sizeof(buffer));
        close(fd);
        if (count > 0) {
            const auto* end = buffer + count;
            const char* p = buffer;
            while (p != end && *p != ' ') ++p;
            while (p != end && *p == ' ') ++p;
            std::uint64_t pages{};
            const auto size = sysconf(_SC_PAGESIZE);
            if (size > 0 && std::from_chars(p, end, pages).ec == std::errc{})
                result.resident = pages * size;
        }
    }
#elif defined(__APPLE__)
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS)
        result.resident = info.resident_size;
#endif
#endif
    // The OS may update its high-water mark and resident page counters at different times.
    result.peak = std::max(result.peak, result.resident);
    return result;
}
}
