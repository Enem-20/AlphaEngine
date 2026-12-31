#pragma once

#if !ALPHA_PS1
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#include <string>
#include <string_view>

namespace Alpha::LuaDebug {
using Path = std::filesystem::path;
using Id = std::uint64_t;

constexpr Id extend(Id id, std::string_view bytes) {
    for (unsigned char ch : bytes) {
        if (ch == '\r') continue;
        id = (id ^ ch) * 1099511628211ULL;
    }
    return id;
}

constexpr Id key(std::string_view bytes) {
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.remove_prefix(3);
    return extend(14695981039346656037ULL, bytes);
}

constexpr Id pathKey(std::string_view name, std::string_view directory = {}, Id id = key("@path:")) {
    auto append = [&](std::string_view part) {
        while (part.starts_with("./") || part.starts_with(".\\")) part.remove_prefix(2);
        for (unsigned char ch : part)
            id = (id ^ (ch == '\\' ? '/' : ch)) * 1099511628211ULL;
    };
    append(directory);
    if (!directory.empty() && directory.back() != '/' && directory.back() != '\\') append("/");
    append(name);
    return id;
}

constexpr Id portableKey(std::string_view name, std::string_view directory = {}) {
    return pathKey(name, directory, key("@portable:"));
}

inline bool publish(const Path& path, auto&& write) {
    auto temp = path;
    temp += ".tmp";
    std::error_code ec;
    if (std::filesystem::is_symlink(std::filesystem::symlink_status(temp, ec))) return false;
    Alpha::IO::OutputFile output(temp, Alpha::IO::binary | Alpha::IO::trunc);
    if (!output) return false;
    write(output);
    output.close();
    if (output) {
        std::filesystem::rename(temp, path, ec);
        if (!ec) return true;
    }
    std::filesystem::remove(temp, ec);
    return false;
}

inline void cleanup(const Path& folder) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(fs::symlink_status(folder, ec))) return;
    for (auto* name : {"owner", "pause", "command", "state", "points", "stopped"}) {
        auto path = folder / name;
        fs::remove(path, ec);
        path += ".tmp";
        fs::remove(path, ec);
    }
}

inline bool live(const Path& folder) {
    using Clock = std::filesystem::file_time_type::clock;
    std::error_code ec;
    const auto mark = std::filesystem::last_write_time(folder / "owner", ec);
    return !ec && Clock::now() - mark < std::chrono::seconds(15);
}
}
#endif
