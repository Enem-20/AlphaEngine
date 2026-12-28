#pragma once

#if !ALPHA_PS1
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <string>
#include <string_view>

namespace Alpha::LuaDebug {
using Path = std::filesystem::path;
using Id = std::uint64_t;

inline Id key(std::string_view bytes) {
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
    Id id = 14695981039346656037ULL;
    for (unsigned char ch : bytes) {
        if (ch == '\r') continue;
        id = (id ^ ch) * 1099511628211ULL;
    }
    return id;
}

inline bool publish(const Path& path, auto&& write) {
    auto temp = path;
    temp += ".tmp";
    std::error_code ec;
    if (std::filesystem::is_symlink(std::filesystem::symlink_status(temp, ec))) return false;
    std::ofstream output(temp, std::ios::binary | std::ios::trunc);
    if (!output) return false;
    write(output);
    output.close();
    if (!output) return false;
    std::filesystem::rename(temp, path, ec);
    return !ec;
}

inline bool live(const Path& folder) {
    using Clock = std::filesystem::file_time_type::clock;
    std::error_code ec;
    const auto mark = std::filesystem::last_write_time(folder / "owner", ec);
    return !ec && Clock::now() - mark < std::chrono::seconds(15);
}
}
#endif
