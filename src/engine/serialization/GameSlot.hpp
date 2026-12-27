#pragma once

#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <cstring>

namespace Alpha::Engine {

namespace detail { class PackedSlots; }

class GameSlot {
    friend class detail::PackedSlots;
    static constexpr unsigned blockSize = 8192;
    static constexpr unsigned payload = 272;
    static constexpr unsigned maxBlocks = 15;
    struct Block {
        alignas(4) unsigned char first[blockSize];
        unsigned char* data = first;
        unsigned bytes = blockSize;
#if ALPHA_PS1
        unsigned char* previous{};
#endif
        Block() = default;
        Block(const Block&) = delete;
        Block& operator=(const Block&) = delete;
        ~Block() {
            if (data != first) detail::resourceArena().release(data);
#if ALPHA_PS1
            if (previous) detail::resourceArena().release(previous);
#endif
        }

        Status resize(unsigned blocks, bool retainFirst) {
            if (!blocks || blocks > maxBlocks) return fail("Invalid save block count");
            const unsigned required = blocks * blockSize;
            if (required == bytes) return {};
            if (data != first) detail::resourceArena().release(data);
            data = first;
            bytes = blockSize;
            if (blocks == 1) return {};
            auto* buffer = static_cast<unsigned char*>(detail::resourceArena().allocate(required));
            if (!buffer) return fail("Insufficient memory for save blocks");
            if (retainFirst) std::memcpy(buffer, first, blockSize);
            data = buffer;
            bytes = required;
            return {};
        }

        Status prepare(unsigned blocks, [[maybe_unused]] bool existing) {
#if ALPHA_PS1
            if (existing) {
                if (blocks > bytes / blockSize)
                    return fail("Save exceeds the allocated card blocks. Use a new slot name");
                previous = static_cast<unsigned char*>(detail::resourceArena().allocate(bytes));
                if (!previous) return fail("Insufficient memory to protect the previous save");
                std::memcpy(previous, data, bytes);
                return {};
            }
#endif
            return resize(blocks, false);
        }

        void put(unsigned offset, unsigned word) {
            for (unsigned i = 0; i < 4; ++i) data[offset + i] = word >> (8 * i);
        }
        unsigned get(unsigned offset) const {
            unsigned word = 0;
            for (unsigned i = 0; i < 4; ++i) word |= unsigned(data[offset + i]) << (8 * i);
            return word;
        }
    };
    [[nodiscard]] static Result<bool> fetch(const char* name, Block& block);
    [[nodiscard]] static Status store(const char* name, Block& block, bool existing);

    static bool valid(const char* name) {
        if (!name || !*name) return false;
        for (unsigned n = 0; name[n]; ++n) {
            const char c = name[n];
            if (n >= 11 || !((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_'))
                return false;
        }
        return true;
    }

    static unsigned checksum(const void* bytes, unsigned count) {
        const auto* data = static_cast<const unsigned char*>(bytes);
        unsigned crc = ~0u;
        for (unsigned i = 0; i < count; ++i) {
            crc ^= data[i];
            for (unsigned bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
        }
        return ~crc;
    }

    static Status prepareRead(const char* name, Block& block, unsigned fileBytes = 0) {
        const unsigned blocks = block.data[3];
        const unsigned count = block.get(264);
        if (!blocks || blocks > maxBlocks || (fileBytes && fileBytes != blocks * blockSize) ||
            (block.get(0) & 0xffffffu) != 0x114353u || block.get(256) != 0x31504c41u ||
            block.get(260) != checksum(name, std::strlen(name)) || !count || count > blocks * blockSize - payload)
            return fail("Invalid save signature, block count or length");
        return block.resize(blocks, true);
    }

    static bool verify(const Block& block) {
        return block.get(268) == checksum(block.data + payload, block.get(264));
    }

    static void header(const char* name, Block& block) {
        std::memset(block.data, 0, block.bytes);
        block.put(0, 0x114353u | ((block.bytes / blockSize) << 24));
        for (unsigned i = 0; name[i]; ++i) {
            const char c = name[i];
            const unsigned code = c == '-' ? 0x817c : c == '_' ? 0x8151 :
                                  c >= 'A' ? 0x8260 + c - 'A' : 0x824f + c - '0';
            block.data[4 + 2 * i] = code >> 8;
            block.data[5 + 2 * i] = code;
        }
        block.put(96, 0x7fff2008);
        block.put(100, 0x2bff7f20);
        for (int y = 0; y < 16; ++y) {
            for (int x = 0; x < 16; ++x) {
                const int d = x < 8 ? 7 - x : x - 8;
                const unsigned color = (y > 1 && y < 14 && (d == y / 2 || (y == 9 && d < 5))) ?
                    1 + (y / 5) : 0;
                block.data[128 + y * 8 + x / 2] |= color << (4 * (x & 1));
            }
        }
        block.put(256, 0x31504c41u);
        block.put(260, checksum(name, std::strlen(name)));
    }

public:
    static constexpr unsigned capacity = blockSize - payload;
    static constexpr unsigned maxCapacity = maxBlocks * blockSize - payload;

    [[nodiscard]] static Status write(const char* name, const void* bytes, unsigned size) {
        if (!valid(name) || !bytes || !size || size > capacity) return fail("Invalid save slot or size");
        return encode(name, [&](void* target, unsigned) -> Result<unsigned> {
            std::memcpy(target, bytes, size);
            return size;
        });
    }

    template<class Encode>
    [[nodiscard]] static Status encode(const char* name, Encode&& encode) {
        return GameSlot::encode(name, encode, [](const void*, unsigned) -> Status { return {}; });
    }

    template<class Encode, class Check>
    [[nodiscard]] static Status encode(const char* name, Encode&& encode, Check&& check) {
        return encodeSized(name, capacity, encode, check);
    }

private:
    template<class Encode, class Check>
    static Status encodeSized(const char* name, unsigned required, Encode&& encode, Check&& check) {
        if (!valid(name)) return fail("Invalid save slot");
        if (!required || required > maxCapacity) return fail("Save exceeds memory card capacity");
        Block block;
        auto found = fetch(name, block);
        if (!found) return fail(found.error());
        if (*found) {
            if (!verify(block)) return fail("Refusing to replace unknown or damaged save");
            if (auto valid = check(block.data + payload, block.get(264)); !valid) return valid;
        }
        const unsigned blocks = (required + payload + blockSize - 1) / blockSize;
        if (auto status = block.prepare(blocks, *found); !status) return status;
        header(name, block);
        const unsigned limit = blocks * blockSize - payload;
        auto size = encode(block.data + payload, limit);
        if (!size) return fail(size.error());
        if (!*size || *size > limit) return fail("Invalid encoded slot size");
        block.put(264, *size);
        block.put(268, checksum(block.data + payload, *size));
        return store(name, block, *found);
    }

public:
    template<bool AllowMissing = false, class Decode>
    [[nodiscard]] static Status decode(const char* name, Decode&& decode) {
        if (!valid(name)) return fail("Invalid save slot");
        Block block;
        auto found = fetch(name, block);
        if (!found) return fail(found.error());
        if (!*found) {
            if constexpr (AllowMissing) return {};
            return fail("Save slot not found");
        }
        if (!verify(block)) return fail("Invalid save checksum");
        return decode(static_cast<const void*>(block.data + payload), block.get(264));
    }

    [[nodiscard]] static Result<bool> exists(const char* name) {
        bool present = false;
        auto status = decode<true>(name, [&](const void*, unsigned) -> Status {
            present = true;
            return {};
        });
        if (!status) return fail(status.error());
        return present;
    }

    [[nodiscard]] static Result<unsigned> size(const char* name) {
        unsigned bytes{};
        auto status = decode(name, [&](const void*, unsigned count) -> Status {
            bytes = count;
            return {};
        });
        if (!status) return fail(status.error());
        return bytes;
    }

    [[nodiscard]] static Result<unsigned> readIfPresent(const char* name, void* bytes, unsigned limit) {
        if (!valid(name) || !bytes || !limit) return fail("Invalid save slot or output");
        unsigned size{};
        auto status = decode<true>(name, [&](const void* source, unsigned count) -> Status {
            if (count > limit) return fail("Save exceeds output capacity");
            std::memcpy(bytes, source, count);
            size = count;
            return {};
        });
        if (!status) return fail(status.error());
        return size;
    }

    [[nodiscard]] static Result<unsigned> read(const char* name, void* bytes, unsigned limit) {
        auto count = readIfPresent(name, bytes, limit);
        if (count && !*count) return fail("Save slot not found");
        return count;
    }
};

}
