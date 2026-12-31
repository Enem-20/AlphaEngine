#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <cstdint>
#include <filesystem>
#include <Alpha/Contracts/IO.hpp>
#include <string>
#include <string_view>

#if defined(__linux__)
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#elif defined(_WIN32)
#include <fileapi.h>
#include <handleapi.h>
#include <libloaderapi.h>
#endif

namespace Editor {
struct AssetFingerprint {
    std::string identity, digest;
    std::uintmax_t size{};
    std::int64_t stamp{};

private:
    using Path = std::filesystem::path;
    using Result = Alpha::Engine::Result<AssetFingerprint>;
    struct Digest {
        std::uint64_t value{14695981039346656037ull};

        void append(std::string_view bytes) {
            for (unsigned char byte : bytes) value = (value ^ byte) * 1099511628211ull;
        }
        std::string hex() const {
            std::string text(16, '0');
            for (unsigned i = 0; i < 16; ++i)
                text[15 - i] = "0123456789abcdef"[(value >> (4 * i)) & 15];
            return text;
        }
    };

    static std::string nativeId(const char* system, std::uint64_t device, std::uint64_t file, std::uint64_t birth) {
        if (!file) return {};
        std::string id = birth ? "+" : "";
        id += system;
        id += std::to_string(device) + ":" + std::to_string(file);
        if (birth) id += ":" + std::to_string(birth);
        return id;
    }
#if defined(_WIN32)
    static bool stableCreationTime() {
        static const bool stable = [] {
            auto module = GetModuleHandleW(L"ntdll.dll");
            return module && !GetProcAddress(module, "wine_get_version");
        }();
        return stable;
    }
#endif
    static Result metadata(const Path& path) {
        using Alpha::Engine::fail;
#if defined(__linux__)
        auto nanos = [](const auto& time) {
            return std::uint64_t(time.tv_sec) * 1000000000ull + time.tv_nsec;
        };
#if defined(STATX_BTIME)
        struct statx info{};
        constexpr unsigned required = STATX_TYPE | STATX_INO | STATX_SIZE | STATX_MTIME;
        if (::statx(AT_FDCWD, path.c_str(), AT_SYMLINK_NOFOLLOW, required | STATX_BTIME, &info) == 0 &&
            (info.stx_mask & required) == required) {
            if (!S_ISREG(info.stx_mode)) return fail("Expected a regular asset file");
            auto birth = info.stx_mask & STATX_BTIME ? nanos(info.stx_btime) : 0;
            const auto dev = makedev(info.stx_dev_major, info.stx_dev_minor);
            return AssetFingerprint{nativeId("posix:", dev, info.stx_ino, birth), {}, info.stx_size,
                                    std::int64_t(nanos(info.stx_mtime))};
        }
#endif
        struct stat data{};
        if (::lstat(path.c_str(), &data) != 0 || !S_ISREG(data.st_mode))
            return fail("Cannot inspect asset file");
        return AssetFingerprint{nativeId("posix:", data.st_dev, data.st_ino, 0), {}, std::uintmax_t(data.st_size),
                                std::int64_t(nanos(data.st_mtim))};
#else
        namespace fs = std::filesystem;
        std::error_code ec;
        if (!fs::is_regular_file(fs::symlink_status(path, ec)) || ec)
            return fail("Expected a regular asset file");
#if defined(_WIN32)
        auto file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            BY_HANDLE_FILE_INFORMATION info{};
            const bool ok = GetFileInformationByHandle(file, &info);
            CloseHandle(file);
            if (ok) {
                auto combine = [](DWORD high, DWORD low) { return std::uint64_t(high) << 32 | low; };
                auto time = [&](FILETIME value) { return combine(value.dwHighDateTime, value.dwLowDateTime); };
                const auto birth = info.dwVolumeSerialNumber && stableCreationTime() ? time(info.ftCreationTime) : 0;
                auto id = nativeId("win:", info.dwVolumeSerialNumber, combine(info.nFileIndexHigh, info.nFileIndexLow),
                                   birth);
                return AssetFingerprint{std::move(id), {}, combine(info.nFileSizeHigh, info.nFileSizeLow),
                                        std::int64_t(time(info.ftLastWriteTime))};
            }
        }
#endif
        auto size = fs::file_size(path, ec);
        if (ec) return fail(ec.message());
        auto time = fs::last_write_time(path, ec);
        if (ec) return fail(ec.message());
        return AssetFingerprint{{}, {}, size, time.time_since_epoch().count()};
#endif
    }
    bool matches(const AssetFingerprint& other) const {
        return size == other.size && stamp == other.stamp && identity == other.identity;
    }

public:
    bool current(const Path& path) const {
        auto file = metadata(path);
        return file && matches(*file);
    }
    static std::string hash(std::string_view bytes) {
        Digest digest;
        digest.append(bytes);
        return digest.hex();
    }
    static Result read(const Path& path, const AssetFingerprint* cache = nullptr) {
        using Alpha::Engine::fail;
        auto result = metadata(path);
        if (!result) return result;
        if (cache && result->matches(*cache) && cache->digest.size() == 16 &&
            cache->digest.find_first_not_of("0123456789abcdef") == std::string::npos)
            return *cache;
        Alpha::IO::InputFile file(path, Alpha::IO::binary);
        if (!file) return fail("Cannot open asset for fingerprinting");
        char block[64 * 1024];
        std::uintmax_t count{};
        Digest digest;
        while (file.read(block, sizeof(block)) || file.gcount()) {
            const auto n = std::size_t(file.gcount());
            count += n;
            if (count > result->size) return fail("Asset grew during fingerprinting");
            digest.append({block, n});
        }
        if (file.bad() || !file.eof() || count != result->size)
            return fail("Cannot read complete asset for fingerprinting");
        auto current = metadata(path);
        if (!current || !result->matches(*current)) return fail("Asset changed during fingerprinting");
        result->digest = digest.hex();
        return result;
    }
};
}
