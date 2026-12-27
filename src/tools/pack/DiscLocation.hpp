#pragma once

#include "Pack.hpp"

namespace pack {

inline std::optional<U32> discLocationAddress(const fs::path& path) {
    context = utf8(path);
    std::ifstream map(path);
    std::string line;
    while (std::getline(map, line)) {
        if (!line.starts_with("alpha_ps1_archive ")) continue;
        std::string name, type;
        U32 address, size;
        if (!(std::istringstream(line) >> name >> type >> std::hex >> address >> size) || size != 12)
            error("Invalid disc location symbol");
        return address;
    }
    if (!map.eof()) error("Cannot read executable map");
    return {};
}

inline U32 archiveSector(const fs::path& path) {
    context = utf8(path);
    std::ifstream layout(path);
    std::string line;
    while (std::getline(layout, line)) {
        std::string directive, name;
        U32 sector;
        if (std::istringstream(line) >> directive >> name >> sector && directive == "#define" &&
            name == "LBA_GAME_PAK" && sector && sector < 100 * 60 * 75) return sector;
    }
    error("Missing or invalid GAME.PAK sector");
}

inline void stageDiscExecutable(const fs::path& source, const fs::path& map, const fs::path& archive,
                                const fs::path& layout, const fs::path& output) {
    auto exe = read(source, 2 * 1024 * 1024);
    if (const auto address = discLocationAddress(map)) {
        context = utf8(source);
        if (exe.size() < 2048 || !exe.starts_with("PS-X EXE")) error("Invalid PS-X EXE");
        const auto base = dword(exe, 24);
        if (*address < base || *address - base >= exe.size() - 2048) error("Disc location outside executable");
        const auto offset = 2048 + (*address - base);
        if (exe.compare(offset, 12, Bytes(12, '\xff'))) error("Invalid disc location slot");
        const auto sector = archiveSector(layout);
        context = utf8(archive);
        std::error_code ec;
        const auto size = fs::file_size(archive, ec);
        Bytes header(2048, 0);
        if (ec || !size || size % 2048 || size > 0x7fffffff ||
            !std::ifstream(archive, std::ios::binary).read(header.data(), header.size()) ||
            !header.starts_with("APK2") || crc(View(header).substr(0, 2044)) != dword(header, 2044))
            error("Invalid disc archive");
        Bytes location;
        u32(location, sector);
        u32(location, size);
        location.append(header, 2044, 4);
        exe.replace(offset, location.size(), location);
    }
    context = utf8(output);
    std::ofstream file(output, std::ios::binary);
    file.write(exe.data(), exe.size());
    file.close();
    if (!file) error("Cannot write disc executable");
}

}
