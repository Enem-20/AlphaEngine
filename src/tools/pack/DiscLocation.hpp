#pragma once

#include <Alpha/Contracts/IO.hpp>
#include "Pack.hpp"
#include <Alpha/Contracts/DiscLocation.hpp>

namespace pack {
using Alpha::Engine::detail::DiscLocation;

inline std::optional<U32> discLocationAddress(const fs::path& path) {
    context = utf8(path);
    Alpha::IO::InputFile map(path);
    std::string line;
    while (Alpha::IO::getline(map, line)) {
        if (!line.starts_with(DiscLocation::symbol)) continue;
        std::string name, type;
        U32 address, size;
        Alpha::IO::Reader fields(line);
        if (!(fields >> name) || name != DiscLocation::symbol) continue;
        if (!(fields >> type >> Alpha::IO::hex >> address >> size) || size != sizeof(DiscLocation))
            error("Invalid disc location symbol");
        return address;
    }
    if (!map.eof()) error("Cannot read executable map");
    return {};
}

inline U32 archiveSector(const fs::path& path) {
    context = utf8(path);
    Alpha::IO::InputFile layout(path);
    std::string line;
    while (Alpha::IO::getline(layout, line)) {
        std::string directive, name;
        U32 sector;
        if (Alpha::IO::Reader(line) >> directive >> name >> sector && directive == "#define" &&
            name == "LBA_GAME_PAK" && sector && sector < DiscLocation::sectorLimit) return sector;
    }
    error("Missing or invalid GAME.PAK sector");
}

inline void stageDiscExecutable(const fs::path& source, const fs::path& map, const fs::path& archive,
                                const fs::path& layout, const fs::path& output, bool required) {
    constexpr auto sectorBytes = DiscLocation::sectorBytes;
    constexpr auto checksum = DiscLocation::checksumOffset;
    auto exe = read(source, 2 * 1024 * 1024);
    if (const auto address = discLocationAddress(map)) {
        context = utf8(source);
        if (exe.size() < sectorBytes || !exe.starts_with("PS-X EXE")) error("Invalid PS-X EXE");
        const auto base = dword(exe, 24);
        if (*address < base || *address - base >= exe.size() - sectorBytes) error("Disc location outside executable");
        const auto offset = sectorBytes + (*address - base);
        if (exe.compare(offset, sizeof(DiscLocation), Bytes(sizeof(DiscLocation), '\xff'))) error("Invalid disc location slot");
        const auto sector = archiveSector(layout);
        context = utf8(archive);
        std::error_code ec;
        const auto size = fs::file_size(archive, ec);
        Bytes header(sectorBytes, 0);
        if (ec || !size || size % sectorBytes || size > 0x7fffffff ||
            !Alpha::IO::InputFile(archive, Alpha::IO::binary).read(header.data(), header.size()) ||
            !header.starts_with("APK2") || crc(View(header).substr(0, checksum)) != dword(header, checksum))
            error("Invalid disc archive");
        Bytes location;
        u32(location, sector);
        u32(location, size);
        location.append(header, checksum, 4);
        exe.replace(offset, location.size(), location);
    } else if (required) error("Missing PS1 archive location symbol");
    context = utf8(output);
    Alpha::IO::OutputFile file(output, Alpha::IO::binary);
    file.write(exe.data(), exe.size());
    file.close();
    if (!file) error("Cannot write disc executable");
}

}
