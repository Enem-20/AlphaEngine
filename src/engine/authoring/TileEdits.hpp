#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Alpha::Authoring {
// Host-only round-trip between the editor and the converter. Every number
// uses little endian encoding, independent of the machine running the tools.
struct TileEdits {
    using Pattern = std::array<unsigned, 8>;
    std::vector<Pattern> tiles;
    std::vector<unsigned short> colors;
    std::uint64_t source{};

    static constexpr std::uint64_t hash(std::string_view s) {
        std::uint64_t n = 14695981039346656037ull;
        for (unsigned char c : s) n = (n ^ c) * 1099511628211ull;
        return n;
    }

    std::string encode() const {
        std::string bytes = "MDT1";
        auto put = [&](std::uint64_t value, unsigned size) {
            for (unsigned i = 0; i < size; ++i) bytes += char((value >> (8*i)) & 255);
        };
        put(source, 8);
        put(colors.size(), 2);
        put(tiles.size(), 2);
        for (auto color : colors) put(color, 2);
        for (auto& tile : tiles)
            for (auto row : tile) put(row, 4);
        put(hash(bytes), 8);
        return bytes;
    }

    template<class Raster>
    static TileEdits from(const Raster& raster, unsigned count) {
        TileEdits edits;
        edits.colors.assign(raster.colors.begin(), raster.colors.begin() + count);
        edits.tiles.assign(raster.tiles.begin(), raster.tiles.end());
        // Include assignments of tile/palette indices, so a new arrangement
        // of otherwise identical patterns invalidates an earlier edit.
        auto bytes = edits.encode();
        for (auto cell : raster.cells) {
            bytes += char(cell & 255);
            bytes += char(cell >> 8);
        }
        edits.source = hash(bytes);
        return edits;
    }

    bool decode(std::string_view bytes) {
        if (bytes.size() < 24 || !bytes.starts_with("MDT1")) return false;
        std::size_t offset = 4;
        auto get = [&](unsigned size) {
            std::uint64_t n{};
            for (unsigned i = 0; i < size; ++i)
                n |= std::uint64_t(std::uint8_t(bytes[offset++])) << (8*i);
            return n;
        };
        TileEdits next;
        next.source = get(8);
        auto banks = unsigned(get(2)), patterns = unsigned(get(2));
        if (banks < 16 || banks > 64 || banks % 16 || !patterns || patterns > 1536 ||
            bytes.size() != 24 + banks * 2 + patterns * 32) return false;
        next.colors.resize(banks);
        next.tiles.resize(patterns);
        for (auto& c : next.colors) {
            c = static_cast<unsigned short>(get(2));
            if (c & ~0x0eee) return false;
        }
        for (auto& tile : next.tiles)
            for (auto& row : tile) row = unsigned(get(4));
        if (next.tiles.front() != Pattern{} || get(8) != hash(bytes.substr(0, bytes.size()-8))) return false;
        *this = std::move(next);
        return true;
    }

    bool accepts(const TileEdits& edited) const {
        return source == edited.source && colors.size() == edited.colors.size() && tiles.size() == edited.tiles.size();
    }

    unsigned pixel(unsigned tile, unsigned x, unsigned y) const {
        return (tiles[tile][y] >> ((7-x)*4)) & 15;
    }
    bool paint(unsigned tile, unsigned x, unsigned y, unsigned pen) {
        if (!tile || tile >= tiles.size() || x >= 8 || y >= 8 || pen >= 16) return false;
        const unsigned shift = (7-x)*4;
        auto& row = tiles[tile][y];
        row = (row & ~(15u << shift)) | (pen << shift);
        return true;
    }
};
}
