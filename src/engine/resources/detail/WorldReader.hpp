#pragma once

#include <Alpha/Engine/GameAssets.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <span>
#if ALPHA_PS1
#include <Alpha/Engine/detail/DiscTransfer.hpp>
#else
#include <chrono>
#include <future>
#if !ALPHA_PACKED_GAME
#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#endif
#endif

namespace Alpha::Engine::detail {

// Only these region buffers own streamed bytes. They do not enter the persistent asset cache.
struct RegionBuffer {
    unsigned char* data{};
    RegionBuffer() = default;
    RegionBuffer(const RegionBuffer&) = delete;
    RegionBuffer& operator=(const RegionBuffer&) = delete;
    ~RegionBuffer() { clear(); }
    void clear() noexcept {
        resourceArena().release(data);
        data = nullptr;
    }
    bool allocate(unsigned bytes) {
        if (data || !bytes) return false;
        data = static_cast<unsigned char*>(resourceArena().allocate(bytes));
        return data != nullptr;
    }
};

struct RegionRecord {
    unsigned bytes{};
#if ALPHA_PS1
    unsigned first{}, skip{};
    unsigned allocation() const {
        constexpr unsigned payload = 2044;
        return ((skip + bytes + payload - 1) / payload) * 2048;
    }
#else
    unsigned allocation() const { return bytes; }
#endif
};

class WorldReader {
#if ALPHA_PS1
    DiscTransfer transfer_;
    unsigned validated_{};
#else
    std::future<Status> request_;
#if !ALPHA_PACKED_GAME
    std::filesystem::path root_;
    static std::filesystem::path utf8(const char* name) {
        std::u8string text;
        text.resize(std::strlen(name));
        std::memcpy(text.data(), name, text.size());
        return std::filesystem::path(text);
    }
    static Result<std::filesystem::path> local(const std::filesystem::path& root, const char* name) {
        namespace fs = std::filesystem;
        std::error_code ec;
        auto file = fs::canonical(root / utf8(name), ec);
        if (ec || !fs::is_regular_file(file, ec)) return fail("Missing region file");
        auto relative = file.lexically_relative(root);
        if (relative.empty() || *relative.begin() == "..") return fail("Region outside asset root");
        return file;
    }
#endif
#endif

public:
    WorldReader() = default;
    WorldReader(const WorldReader&) = delete;
    WorldReader& operator=(const WorldReader&) = delete;
    ~WorldReader() { finish(); }

#if ALPHA_PS1
    static bool available() { return DiscTransfer::available(); }
#else
    // Each channel owns its future. The file table is indexed once per stream.
    void shareIndex([[maybe_unused]] const WorldReader& indexed) {
#if !ALPHA_PACKED_GAME
        root_ = indexed.root_;
#endif
    }
#endif

    void finish() {
#if ALPHA_PS1
        transfer_.wait();
#else
        if (request_.valid()) request_.wait();
        request_ = {};
#endif
    }

    // Resolve the archive index once, at scene setup. No directory seeks in the frame loop.
    Status index([[maybe_unused]] auto& runtime, auto regions, RegionRecord* records) {
#if ALPHA_PACKED_GAME || ALPHA_PS1
        GameAssets archive;
        if (auto status = archive.openBuffered(); !status) return status;
        for (unsigned i = 0; i < regions.size(); ++i) {
            auto file = archive.stream(regions[i].path);
            if (!file) return fail(file.error());
            records[i].bytes = file->size();
#if ALPHA_PS1
            static_assert(GameAssets::payload == 2044 && GameAssets::sectorBytes == 2048);
            if (file->size() > 2097152) return fail("Region exceeds addressable memory");
            records[i].first = archive.firstSector_ + file->base_ / GameAssets::payload;
            records[i].skip = file->base_ % GameAssets::payload;
#endif
        }
#else
        auto resources = runtime.resources();
        auto root = resources.access(".", [](const auto& lease, const char*) {
            using Backend = typename decltype(resources)::Backend;
            return Backend::localRoot(lease);
        });
        if (!root) return fail(root.error());
        std::error_code ec;
        root_ = std::filesystem::canonical(utf8(root->c_str()), ec);
        if (ec) return fail("Missing asset directory");
        for (unsigned i = 0; i < regions.size(); ++i) {
            auto path = local(root_, regions[i].path);
            if (!path) return fail(path.error());
            auto length = std::filesystem::file_size(*path, ec);
            if (ec || length > ~0u) return fail("Invalid region size");
            records[i].bytes = static_cast<unsigned>(length);
        }
#endif
        return {};
    }

    // Packed desktop reads may continue straight into decoding on the same job.
    // The continuation only owns staging data. A successful poll is the handoff.
    template<class Decode = std::nullptr_t>
    Status begin([[maybe_unused]] auto& runtime, [[maybe_unused]] const char* path, const RegionRecord& record,
                 unsigned char* dest, [[maybe_unused]] Decode decode = {}) {
#if ALPHA_PS1
        validated_ = 0;
        return transfer_.start(record.first, record.allocation() / GameAssets::sectorBytes, dest);
#else
        const unsigned bytes = record.bytes;
#if ALPHA_PACKED_GAME
        auto task = [name = std::string(path), bytes, dest, decode]() -> Status {
            GameAssets pack;
            if (auto status = pack.open(); !status) return status;
            auto file = pack.stream(name.c_str());
            if (!file || file->size() != bytes) return fail("Region changed since indexing");
            auto read = file->read(dest, bytes);
            if (!read || *read != bytes) return fail("Cannot read region");
            if constexpr (!std::is_same_v<Decode, std::nullptr_t>) return decode(dest, bytes);
            return {};
        };
#else
        auto task = [source = root_, name = std::string(path), bytes, dest]() -> Status {
            auto path = local(source, name.c_str());
            if (!path) return fail(path.error());
            Alpha::IO::InputFile in(*path, Alpha::IO::binary | Alpha::IO::ate);
            if (!in || in.tellg() != std::int64_t(bytes)) return fail("Region changed since indexing");
            if (!in.seekg(0).read(reinterpret_cast<char*>(dest), bytes)) return fail("Cannot read region");
            return {};
        };
#endif
        request_ = runtime.jobs().submit(std::move(task));
        if (!request_.valid()) return fail("Cannot schedule region read");
        return {};
#endif
    }

    Result<bool> poll([[maybe_unused]] const RegionRecord& record, [[maybe_unused]] unsigned char* data,
                      [[maybe_unused]] bool cancelled = false) {
#if ALPHA_PS1
        auto completed = transfer_.poll();
        if (!completed || !*completed || cancelled) return completed;
        // Validate and compact one complete sector per tick. The destination never
        // overlaps an unread sector. Defer publishing until every CRC has passed.
        const auto offset = validated_ * GameAssets::payload;
        const auto first = validated_ ? 0u : record.skip;
        const auto left = record.bytes + record.skip - offset;
        const auto end = left < GameAssets::payload ? left : GameAssets::payload;
        const auto* sector = data + validated_ * GameAssets::sectorBytes;
        if (!GameAssets::validSector(sector)) return fail("Region checksum failed");
        std::memmove(data + (offset + first - record.skip), sector + first, end - first);
        ++validated_;
        return left <= GameAssets::payload;
#else
        if (!request_.valid()) return fail("No scheduled region read");
        if (request_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return false;
        if (auto result = request_.get(); !result) return fail(result.error());
        return true;
#endif
    }
};

}
