#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace Alpha::Engine {

namespace detail { struct DiscReadWindow; class WorldReader; }

class GameAssets {
    friend class detail::WorldReader;
    static constexpr unsigned sectorBytes = 2048, payload = 2044;
    static constexpr unsigned headerBytes = 16, recordBytes = 20, orderBytes = 4;
    static unsigned word(const unsigned char* data) {
        return unsigned(data[0]) | unsigned(data[1]) << 8 | unsigned(data[2]) << 16 | unsigned(data[3]) << 24;
    }

    static unsigned checksum(const unsigned char* data) {
        constexpr unsigned table[]{
            0, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
            0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c
        };
        unsigned crc = ~0u;
        for (unsigned i = 0; i < payload; ++i) {
            crc ^= data[i];
            crc = (crc >> 4) ^ table[crc & 15];
            crc = (crc >> 4) ^ table[crc & 15];
        }
        return ~crc;
    }

    struct Mount {
        unsigned bytes;
        const char* error{};
    };

    [[nodiscard]] Mount mount(const char* archive, bool buffered);
    [[nodiscard]] bool fetch(unsigned first, unsigned count, unsigned char* out);
    void unmount();

    static bool validSector(const unsigned char* data) {
        return checksum(data) == word(data + payload);
    }

    const unsigned char* cache(unsigned sector) {
#if ALPHA_PS1
        if (window_) return bufferedSector(sector);
#endif
        if (sector == cached_) return block_;
        cached_ = ~0u;
        if (!fetch(sector, 1, block_) || !validSector(block_)) return nullptr;
        cached_ = sector;
        return block_;
    }

    bool copy(unsigned pos, void* out, unsigned count) {
        if (pos > size_ || count > size_ - pos) return false;
        auto* dst = static_cast<unsigned char*>(out);
        while (count) {
            const unsigned start = pos % payload;
            unsigned n;
            if (!start && count >= 2 * sectorBytes && !(reinterpret_cast<std::uintptr_t>(dst) & 3)) {
                const auto sectors = count / sectorBytes;
                if (!fetch(pos / payload, sectors, dst)) return false;
                for (unsigned i = 0; i < sectors; ++i) {
                    const auto* raw = dst + i * sectorBytes;
                    if (!validSector(raw)) return false;
                    if (i) std::memmove(dst + i * payload, raw, payload);
                }
                n = sectors * payload;
            } else {
                const auto* data = cache(pos / payload);
                if (!data) return false;
                n = count < payload - start ? count : payload - start;
                std::memcpy(dst, data + start, n);
            }
            pos += n;
            dst += n;
            count -= n;
        }
        return true;
    }

    struct Record {
        unsigned hash, name, length, base, bytes;
    };

    [[nodiscard]] Result<Record> record(unsigned index) {
        if (!size_) return fail("Asset archive is closed");
        if (index >= count_) return fail("Asset index out of range");
        unsigned char raw[recordBytes];
        if (!copy(headerBytes + index * recordBytes, raw, sizeof(raw))) return fail("Invalid asset index");
        Record item{word(raw), word(raw + 4), word(raw + 8), word(raw + 12), word(raw + 16)};
        if (!item.length || item.name < headerBytes + count_ * (recordBytes + orderBytes) || item.name > payloadStart_ ||
            item.length > payloadStart_ - item.name) return fail("Invalid asset name");
        if (item.base < payloadStart_ || item.base > size_ || item.bytes > size_ - item.base)
            return fail("Invalid asset range");
        return item;
    }

#if ALPHA_PS1
    unsigned firstSector_{};
    detail::DiscReadWindow* window_{};
    const unsigned char* bufferedSector(unsigned sector);
#else
    void* file_{};
#endif
    unsigned size_{}, count_{}, payloadStart_{}, cached_{~0u}, generation_{};
    alignas(4) unsigned char block_[sectorBytes];

public:
    class Stream {
        friend class GameAssets;
        friend class detail::WorldReader;
        GameAssets* source_{};
        unsigned generation_{}, base_{}, size_{}, cursor_{};

    public:
        unsigned size() const { return size_; }
        unsigned position() const { return cursor_; }
        [[nodiscard]] Status seek(unsigned offset) {
            if (!source_ || source_->generation_ != generation_) return fail("Asset stream is closed");
            if (offset > size_) return fail("Asset offset out of range");
            cursor_ = offset;
            return {};
        }
        [[nodiscard]] Result<unsigned> read(void* out, unsigned capacity) {
            if (!source_ || source_->generation_ != generation_) return fail("Asset stream is closed");
            if (!out && capacity) return fail("Missing asset output buffer");
            const auto bytes = capacity < size_ - cursor_ ? capacity : size_ - cursor_;
            if (!source_->copy(base_ + cursor_, out, bytes)) return fail("Asset sector read or checksum failed");
            cursor_ += bytes;
            return bytes;
        }
    };

    GameAssets() = default;
    GameAssets(const GameAssets&) = delete;
    GameAssets& operator=(const GameAssets&) = delete;
    ~GameAssets() { close(); }

    static const char* defaultArchive() noexcept;
    bool isOpen() const noexcept { return size_ != 0; }
    [[nodiscard]] Status openBuffered(const char* archive = defaultArchive()) { return openArchive(archive, true); }
    [[nodiscard]] Status open(const char* archive = defaultArchive()) { return openArchive(archive, false); }
    bool discardReadBuffer();

private:
    Status openArchive(const char* archive, bool buffered) {
        if (size_) return fail("Asset archive already open");
        if (!archive || !*archive) return fail("Missing archive name");
        const auto [bytes, error] = mount(archive, buffered);
        if (error) return fail(error);
        const auto* header = bytes >= sectorBytes && !(bytes % sectorBytes) ? cache(0) : nullptr;
        if (header && !std::memcmp(header, "APK2", 4)) {
            const unsigned length = word(header + 4);
            count_ = word(header + 8);
            payloadStart_ = word(header + 12);
            if (length && (length - 1) / payload + 1 == bytes / sectorBytes &&
                payloadStart_ >= headerBytes && payloadStart_ <= length &&
                count_ <= (payloadStart_ - headerBytes) / (recordBytes + orderBytes)) {
                size_ = length;
                return {};
            }
        }
        unmount();
        cached_ = ~0u;
        return fail("Invalid asset archive");
    }

public:
    void close() {
        if (size_) {
            unmount();
            ++generation_;
            size_ = 0;
            cached_ = ~0u;
        }
    }

    unsigned count() const { return size_ ? count_ : 0; }

private:
    [[nodiscard]] Result<Record> ordered(unsigned index) {
        if (index >= count()) return fail("Asset index out of range");
        unsigned char ordinal[orderBytes];
        if (!copy(headerBytes + count_ * recordBytes + index * orderBytes, ordinal, sizeof(ordinal)))
            return fail("Invalid asset order index");
        return record(word(ordinal));
    }

    [[nodiscard]] Result<int> comparePrefix(const Record& item, const char* prefix, unsigned length) {
        const unsigned bytes = length < item.length ? length : item.length;
        for (unsigned i = 0; i < bytes;) {
            const auto offset = (item.name + i) % payload;
            const auto n = bytes - i < payload - offset ? bytes - i : payload - offset;
            const auto* data = cache((item.name + i) / payload);
            if (!data) return fail("Invalid asset sector");
            if (int order = std::memcmp(data + offset, prefix + i, n)) return order;
            i += n;
        }
        return item.length < length ? -1 : 0;
    }

    [[nodiscard]] Result<unsigned> describe(const Record& item, char* out, unsigned capacity, unsigned& bytes) {
        if (out || capacity) {
            if (!out || capacity <= item.length) return fail("Invalid asset path buffer");
            if (!copy(item.name, out, item.length)) return fail("Invalid asset sector");
            out[item.length] = '\0';
            unsigned hash = 2166136261u;
            for (unsigned i = 0; i < item.length; ++i) {
                const char c = out[i];
                if (!c || c == '\\' || c == ':' || ((!i || out[i - 1] == '/') && (c == '/' || c == '.')))
                    return fail("Invalid asset path");
                hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
            }
            if (out[item.length - 1] == '/' || hash != item.hash) return fail("Invalid asset path");
        }
        bytes = item.bytes;
        return item.length;
    }

public:
    [[nodiscard]] Result<unsigned> entry(unsigned index, char* out, unsigned capacity, unsigned& bytes) {
        auto item = ordered(index);
        if (!item) return fail(item.error());
        return describe(*item, out, capacity, bytes);
    }

    template<class Visit>
    [[nodiscard]] Result<unsigned> each(const char* prefix, char* scratch, unsigned capacity, Visit&& visit) {
        if (!size_) return fail("Asset archive is closed");
        if (!prefix || !scratch || !capacity) return fail("Missing prefix or path buffer");
        const unsigned length = std::strlen(prefix);
        const unsigned generation = generation_;
        unsigned lo = 0, hi = length ? count_ : 0;
        while (lo < hi) {
            const auto mid = lo + (hi - lo) / 2;
            auto item = ordered(mid);
            if (!item) return fail(item.error());
            auto cmp = comparePrefix(*item, prefix, length);
            if (!cmp) return fail(cmp.error());
            if (*cmp < 0) lo = mid + 1;
            else hi = mid;
        }
        unsigned visited = 0;
        for (unsigned i = lo; i < count_; ++i) {
            auto item = ordered(i);
            if (!item) return fail(item.error());
            auto cmp = comparePrefix(*item, prefix, length);
            if (!cmp) return fail(cmp.error());
            if (*cmp) break;
            unsigned bytes;
            auto copied = describe(*item, scratch, capacity, bytes);
            if (!copied) return fail(copied.error());
            const char* path = scratch;
            if constexpr (std::is_void_v<decltype(visit(path, bytes))>) visit(path, bytes);
            else if (auto status = visit(path, bytes); !status) return fail(status.error());
            if (generation != generation_) return fail("Asset archive changed during iteration");
            ++visited;
        }
        return visited;
    }

    template<unsigned N, class Visit>
    [[nodiscard]] Result<unsigned> each(const char* prefix, char (&scratch)[N], Visit&& visit) {
        return each(prefix, scratch, N, visit);
    }

private:
    [[nodiscard]] Result<bool> lookup(const char* path, Stream& result) {
        if (!size_) return fail("Asset archive is closed");
        if (!path || !*path) return fail("Missing asset path");
        unsigned hash = 2166136261u, length = 0;
        while (path[length]) hash = (hash ^ static_cast<unsigned char>(path[length++])) * 16777619u;
        unsigned lo = 0, hi = count_;
        while (lo < hi) {
            const unsigned mid = lo + (hi - lo) / 2;
            unsigned char key[4];
            if (!copy(headerBytes + mid * recordBytes, key, sizeof(key))) return fail("Invalid asset index");
            if (word(key) < hash) lo = mid + 1;
            else hi = mid;
        }
        for (unsigned index = lo; index < count_; ++index) {
            auto item = record(index);
            if (!item) return fail(item.error());
            if (item->hash != hash) break;
            if (item->length != length) continue;
            auto cmp = comparePrefix(*item, path, length);
            if (!cmp) return fail(cmp.error());
            if (*cmp) continue;
            result.source_ = this;
            result.generation_ = generation_;
            result.base_ = item->base;
            result.size_ = item->bytes;
            return true;
        }
        return false;
    }

    template<class Path> requires requires(const Path& p) { p.lexically_normal().relative_path().generic_u8string(); }
    [[nodiscard]] Result<bool> lookup(const Path& path, Stream& file) {
        const auto key = path.lexically_normal().relative_path().generic_u8string();
        if (key.find(char8_t{}) != key.npos) return fail("Invalid asset path");
        return lookup(reinterpret_cast<const char*>(key.c_str()), file);
    }

public:
    [[nodiscard]] Result<bool> exists(const auto& path) {
        Stream file;
        return lookup(path, file);
    }

    [[nodiscard]] Result<Stream> stream(const auto& path) {
        Stream file;
        auto found = lookup(path, file);
        if (!found) return fail(found.error());
        if (!*found) return fail("Asset not found");
        return file;
    }

    [[nodiscard]] Result<unsigned> size(const auto& path) {
        auto file = stream(path);
        if (!file) return fail(file.error());
        return file->size();
    }

    [[nodiscard]] Result<unsigned> read(const auto& path, void* out, unsigned capacity, unsigned offset = 0) {
        auto file = stream(path);
        if (!file) return fail(file.error());
        if (auto status = file->seek(offset); !status) return fail(status.error());
        return file->read(out, capacity);
    }
};

}
