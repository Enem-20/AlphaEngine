#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#if defined(_WIN32)
#include <fileapi.h>
#endif

namespace Editor {
inline std::filesystem::file_time_type fileStamp(const std::filesystem::path& path, std::error_code& error) {
#if defined(_WIN32)
    WIN32_FILE_ATTRIBUTE_DATA info{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &info)) {
        using namespace std::chrono;
        using Stamp = std::filesystem::file_time_type;
        using Tick = duration<std::int64_t, std::ratio<1, 10000000>>;
        constexpr auto epoch = sys_days{year{1601}/January/1};
        const auto time = info.ftLastWriteTime;
        const auto ticks = (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        error.clear();
        return time_point_cast<Stamp::duration>(Stamp::clock::from_sys(epoch + Tick(ticks)));
    }
#endif
    return std::filesystem::last_write_time(path, error);
}
}
