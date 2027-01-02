#include <Alpha/Engine/VersionedSave.hpp>

#include <array>
#include <atomic>
#include <cstdint>
#include <system_error>
#include <type_traits>
#include <utility>

#ifdef _WIN32
#  include <mutex>
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#else
#  include <cerrno>
#  include <cstdio>
#  include <fcntl.h>
#  include <sys/stat.h>
#  include <unistd.h>
#endif

namespace Alpha::Engine {
namespace {
namespace fs = std::filesystem;

using Header = std::array<char, 16>;
constexpr std::uint32_t version = 1;
constexpr std::uint32_t limit = 256u * 1024 * 1024;

void put(Header& header, std::size_t offset, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
        header[offset + i] = static_cast<char>(value >> (8 * i));
}

std::uint32_t get(const Header& header, std::size_t offset) {
    std::uint32_t result = 0;
    for (unsigned i = 0; i < 4; ++i)
        result |= std::uint32_t(static_cast<unsigned char>(header[offset + i])) << (8 * i);
    return result;
}

std::uint32_t checksum(std::string_view payload) {
    static constexpr auto table = [] {
        std::array<std::uint32_t, 256> values{};
        for (std::uint32_t i = 0; i < values.size(); ++i) {
            auto crc = i;
            for (int bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
            values[i] = crc;
        }
        return values;
    }();
    std::uint32_t crc = 0xffffffffu;
    for (char byte : payload)
        crc = (crc >> 8) ^ table[(crc ^ static_cast<unsigned char>(byte)) & 0xff];
    return ~crc;
}

std::unexpected<std::string> ioError(const char* operation, const fs::path& path) {
#ifdef _WIN32
    std::error_code error(static_cast<int>(GetLastError()), std::system_category());
#else
    std::error_code error(errno, std::generic_category());
#endif
    const auto name = path.u8string();
    return fail(std::string(operation) + " " + std::string(name.begin(), name.end()) + ": " + error.message());
}

enum class Mode { Read, CreateExclusive };

class File {
    const fs::path& path_;
    bool temporary_ = false;
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    bool close() noexcept {
        return !valid() || CloseHandle(std::exchange(handle_, INVALID_HANDLE_VALUE));
    }
#else
    int handle_ = -1;
    bool close() noexcept {
        return !valid() || ::close(std::exchange(handle_, -1)) == 0;
    }
#endif

    template<bool Write>
    Status transfer(std::conditional_t<Write, const char, char>* bytes, std::size_t remaining) {
        while (remaining) {
#ifdef _WIN32
            DWORD count{};
            const auto size = static_cast<DWORD>(remaining);
            if constexpr (Write) {
                if (!WriteFile(handle_, bytes, size, &count, nullptr)) return ioError("Write save", path_);
            } else {
                if (!ReadFile(handle_, bytes, size, &count, nullptr)) return ioError("Read save", path_);
            }
#else
            ssize_t count;
            if constexpr (Write) count = ::write(handle_, bytes, remaining);
            else count = ::read(handle_, bytes, remaining);
            if (count < 0 && errno == EINTR) continue;
            if (count < 0) return ioError(Write ? "Write save" : "Read save", path_);
#endif
            if (!count) return fail(Write ? "Incomplete save write" : "Truncated save");
            bytes += count;
            remaining -= static_cast<std::size_t>(count);
        }
        return {};
    }

public:
    explicit File(const fs::path& path) : path_(path) {}
    Status open(Mode mode) {
        const bool reading = mode == Mode::Read;
#ifdef _WIN32
        handle_ = CreateFileW(path_.c_str(), reading ? GENERIC_READ : GENERIC_WRITE,
            reading ? FILE_SHARE_READ | FILE_SHARE_DELETE : 0, nullptr,
            reading ? OPEN_EXISTING : CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (!valid() && !reading &&
            (GetLastError() == ERROR_FILE_EXISTS || GetLastError() == ERROR_ALREADY_EXISTS)) return {};
#else
        const int flags = reading ? O_RDONLY | O_NONBLOCK : O_WRONLY | O_CREAT | O_EXCL;
        handle_ = ::open(path_.c_str(), flags | O_CLOEXEC, 0600);
        if (!valid() && !reading && errno == EEXIST) return {};
#endif
        if (!valid()) return ioError("Open save", path_);
        temporary_ = !reading;
        return {};
    }

    ~File() {
        close();
        if (temporary_) {
            std::error_code ignored;
            fs::remove(path_, ignored);
        }
    }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    bool valid() const noexcept {
#ifdef _WIN32
        return handle_ != INVALID_HANDLE_VALUE;
#else
        return handle_ != -1;
#endif
    }

    Result<std::uint64_t> size() const {
#ifdef _WIN32
        LARGE_INTEGER size;
        if (!GetFileSizeEx(handle_, &size)) return ioError("Measure save", path_);
        return static_cast<std::uint64_t>(size.QuadPart);
#else
        struct stat info{};
        if (::fstat(handle_, &info) != 0) return ioError("Measure save", path_);
        if (!S_ISREG(info.st_mode)) return fail("Expected a regular save file");
        return static_cast<std::uint64_t>(info.st_size);
#endif
    }

    Status read(char* data, std::size_t size) { return transfer<false>(data, size); }
    Status write(std::string_view bytes) { return transfer<true>(bytes.data(), bytes.size()); }
#ifndef _WIN32
    Status permissions(fs::perms value) {
        if (::fchmod(handle_, static_cast<mode_t>(value & fs::perms::mask) & 0777) != 0)
            return ioError("Set document permissions", path_);
        return {};
    }
#endif

    Status finishCreation() {
        if (!close()) return ioError("Close document", path_);
        temporary_ = false;
        return {};
    }

    Status publish(const fs::path& destination) {
#ifdef _WIN32
        if (!FlushFileBuffers(handle_)) return ioError("Flush save", path_);
#else
        while (::fsync(handle_) != 0)
            if (errno != EINTR) return ioError("Flush save", path_);
#endif
        if (!close()) return ioError("Close save", path_);
#ifdef _WIN32
        static std::mutex replaceMutex;
        const std::lock_guard lock(replaceMutex);
        if (!MoveFileExW(path_.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return ioError("Replace save", destination);
#else
        if (::rename(path_.c_str(), destination.c_str()) != 0) return ioError("Replace save", destination);
#endif
        temporary_ = false;
        return {};
    }
};

Status validatePath(const fs::path& path) {
    if (!path.has_filename() || path.filename() == "." || path.filename() == ".." ||
        path.native().find(fs::path::value_type{}) != fs::path::string_type::npos)
        return fail("Invalid save path");
    return {};
}

enum class Envelope { Asav, None };

Status writeFile(const fs::path& path, std::string_view payload, Envelope envelope, bool exclusive = false) {
    if (auto status = validatePath(path); !status) return status;
    if (payload.size() > limit) return fail("Save payload exceeds 256 MiB");
    Header header{'A', 'S', 'A', 'V'};
    if (envelope == Envelope::Asav) {
        put(header, 4, version);
        put(header, 8, static_cast<std::uint32_t>(payload.size()));
        put(header, 12, checksum(payload));
    }

    if (exclusive) {
        File file(path);
        if (auto s = file.open(Mode::CreateExclusive); !s) return s;
        if (!file.valid()) return fail("File already exists");
        if (envelope == Envelope::Asav)
            if (auto s = file.write({header.data(),header.size()}); !s) return s;
        if (auto s = file.write(payload); !s) return s;
        return file.finishCreation();
    }
    const auto directory = path.has_parent_path() ? path.parent_path() : fs::path(".");
    std::error_code error;
    fs::create_directories(directory, error);
    if (error) return fail("Cannot create save directory: " + error.message());
#ifdef _WIN32
    const auto pid = GetCurrentProcessId();
#else
    const auto pid = getpid();
#endif
    static std::atomic_uint64_t serial{};
    for (;;) {
        auto temporary = path;
        temporary += ".tmp-" + std::to_string(pid) + "-" + std::to_string(++serial);
        File file(temporary);
        if (auto status = file.open(Mode::CreateExclusive); !status) return status;
        if (!file.valid()) continue;
        if (envelope == Envelope::Asav) {
            if (auto status = file.write({header.data(), header.size()}); !status) return status;
        }
        if (auto status = file.write(payload); !status) return status;
#ifndef _WIN32
        if (envelope == Envelope::None) {
            auto existing = fs::symlink_status(path, error);
            if (error && error != std::errc::no_such_file_or_directory)
                return fail("Cannot read document permissions: " + error.message());
            if (fs::is_regular_file(existing))
                if (auto status = file.permissions(existing.permissions()); !status) return status;
        }
#endif
        if (auto status = file.publish(path); !status) return status;
        break;
    }
#ifndef _WIN32
    int dir = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir >= 0) {
        while (::fsync(dir) != 0 && errno == EINTR) {}
        ::close(dir);
    }
#endif
    return {};
}

Status validateHeader(const Header& header, std::uintmax_t payloadSize) {
    if (std::string_view(header.data(), 4) != "ASAV") return fail("Invalid save signature");
    if (get(header, 4) != version) return fail("Unsupported save version");
    if (payloadSize != get(header, 8)) return fail("Invalid save length");
    if (payloadSize > limit) return fail("Save payload exceeds 256 MiB");
    return {};
}

Result<std::string> readFile(const fs::path& path, Envelope envelope) {
    if (auto status = validatePath(path); !status)
        return std::unexpected(std::move(status).error());
    File file(path);
    if (auto status = file.open(Mode::Read); !status)
        return std::unexpected(std::move(status).error());
    auto length = file.size();
    if (!length) return std::unexpected(std::move(length).error());
    auto size = *length;
    Header header{};
    if (envelope == Envelope::Asav) {
        if (size < header.size()) return fail("Truncated save header");
        if (auto status = file.read(header.data(), header.size()); !status)
            return std::unexpected(std::move(status).error());
        size -= header.size();
        if (auto status = validateHeader(header, size); !status)
            return std::unexpected(std::move(status).error());
    }
    if (size > limit) return fail("Save payload exceeds 256 MiB");
    std::string payload(static_cast<std::size_t>(size), '\0');
    if (auto status = file.read(payload.data(), payload.size()); !status)
        return std::unexpected(std::move(status).error());
    if (envelope == Envelope::Asav && checksum(payload) != get(header, 12))
        return fail("Save checksum mismatch");
    return payload;
}

}

namespace detail {
Result<std::string_view> savePayload(std::string_view bytes) {
    Header header{};
    if (bytes.size() < header.size()) return fail("Truncated save header");
    bytes.copy(header.data(), header.size());
    bytes.remove_prefix(header.size());
    if (auto status = validateHeader(header, bytes.size()); !status)
        return std::unexpected(std::move(status).error());
    if (checksum(bytes) != get(header, 12)) return fail("Save checksum mismatch");
    return bytes;
}
}

Status writeSaveFile(const fs::path& path, std::string_view payload) {
    return writeFile(path, payload, Envelope::Asav);
}

Result<std::string> readSaveFile(const fs::path& path) {
    return readFile(path, Envelope::Asav);
}

Status createSaveFile(const fs::path& path, std::string_view bytes) {
    return writeFile(path,bytes,Envelope::Asav,true);
}

Status createDocumentFile(const fs::path& path, std::string_view bytes) {
    return writeFile(path,bytes,Envelope::None,true);
}

Status writeDocumentFile(const fs::path& path, std::string_view bytes) {
    return writeFile(path, bytes, Envelope::None);
}

Result<std::string> readDocumentFile(const fs::path& path) {
    return readFile(path, Envelope::None);
}

}
