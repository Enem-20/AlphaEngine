#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Alpha::Engine::Authoring {
class DebugMapping {
    using Path = std::filesystem::path;
    void* data_{};
#if defined(_WIN32)
    HANDLE file_{INVALID_HANDLE_VALUE};

    void* map(const Path& path, std::size_t bytes, bool create) {
        const auto flags = FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_OPEN_REPARSE_POINT |
                           (create ? FILE_FLAG_DELETE_ON_CLOSE : 0);
        file_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE |
                            FILE_SHARE_DELETE, nullptr, create ? CREATE_NEW : OPEN_EXISTING, flags, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) return nullptr;
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(file_, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
            (!create && (info.nFileSizeHigh || info.nFileSizeLow != bytes))) return nullptr;
        auto mapping = CreateFileMappingW(file_, nullptr, PAGE_READWRITE, 0, DWORD(bytes), nullptr);
        if (!mapping) return nullptr;
        auto* data = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, bytes);
        CloseHandle(mapping);
        return data;
    }
    void release() {
        if (data_) UnmapViewOfFile(data_);
        if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
        file_ = INVALID_HANDLE_VALUE;
    }
#else
    Path path_;
    std::size_t bytes_{};
    int file_{-1};
#if defined(__linux__) && (!defined(__ANDROID__) || __ANDROID_API__ >= 30)
    int memory_{-1};
    struct Endpoint {
        std::uint64_t inode;
        int pid, fd;
    };
    static constexpr int seals = F_SEAL_GROW | F_SEAL_SHRINK | F_SEAL_SEAL;

    bool createMemory() {
        memory_ = memfd_create("AlphaGameView", MFD_CLOEXEC | MFD_ALLOW_SEALING);
        struct stat info{};
        if (memory_ < 0 || ftruncate(memory_, bytes_) || fcntl(memory_, F_ADD_SEALS, seals) ||
            fstat(memory_, &info)) return false;
        Endpoint endpoint{info.st_ino, getpid(), memory_};
        return ::write(file_, &endpoint, sizeof(endpoint)) == sizeof(endpoint);
    }
    bool connectMemory() {
        Endpoint endpoint{};
        if (::read(file_, &endpoint, sizeof(endpoint)) != sizeof(endpoint) || endpoint.pid <= 0 || endpoint.fd < 0)
            return false;
        char name[64];
        std::snprintf(name, sizeof(name), "/proc/%d/fd/%d", endpoint.pid, endpoint.fd);
        const int link = ::open(name, O_PATH | O_CLOEXEC);
        if (link < 0) return false;
        struct stat info{};
        if (!fstat(link, &info) && S_ISREG(info.st_mode) && !info.st_nlink && info.st_uid == geteuid() &&
            info.st_ino == endpoint.inode && info.st_size == off_t(bytes_)) {
            std::snprintf(name, sizeof(name), "/proc/self/fd/%d", link);
            memory_ = ::open(name, O_RDWR | O_CLOEXEC);
        }
        ::close(link);
        const auto flags = memory_ < 0 ? -1 : fcntl(memory_, F_GET_SEALS);
        return flags >= 0 && (flags & seals) == seals;
    }
#endif
    void* map(const Path& path, std::size_t bytes, bool create) {
        bytes_ = bytes;
        file_ = ::open(path.c_str(), O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | O_RDWR |
                       (create ? O_CREAT | O_EXCL : 0), 0600);
        if (file_ < 0) return nullptr;
        if (create) path_ = path;
        struct stat info{};
        if (fstat(file_, &info) || !S_ISREG(info.st_mode) || info.st_uid != geteuid()) return nullptr;
#if defined(__linux__) && (!defined(__ANDROID__) || __ANDROID_API__ >= 30)
        if (create ? !createMemory() : info.st_size != sizeof(Endpoint) || !connectMemory()) return nullptr;
        const int source = memory_;
#else
        if (create ? ftruncate(file_, bytes_) != 0 : info.st_size != off_t(bytes_)) return nullptr;
        const int source = file_;
#endif
        void* data = mmap(nullptr, bytes_, PROT_READ | PROT_WRITE, MAP_SHARED, source, 0);
        if (data == MAP_FAILED) return nullptr;
        if (!create) {
            ::close(file_);
            file_ = -1;
#if defined(__linux__) && (!defined(__ANDROID__) || __ANDROID_API__ >= 30)
            ::close(memory_);
            memory_ = -1;
#endif
        }
        return data;
    }
    void release() {
        if (data_) munmap(data_, bytes_);
#if defined(__linux__) && (!defined(__ANDROID__) || __ANDROID_API__ >= 30)
        if (memory_ >= 0) ::close(memory_);
        memory_ = -1;
#endif
        if (file_ < 0) return;
        if (!path_.empty()) {
            struct stat own{}, current{};
            if (!fstat(file_, &own) && !lstat(path_.c_str(), &current) &&
                own.st_dev == current.st_dev && own.st_ino == current.st_ino)
                ::unlink(path_.c_str());
            path_.clear();
        }
        ::close(file_);
        file_ = -1;
    }
#endif

  public:
    DebugMapping() = default;
    DebugMapping(const DebugMapping&) = delete;
    DebugMapping& operator=(const DebugMapping&) = delete;
    ~DebugMapping() { close(); }
    void* open(const Path& path, std::size_t bytes, bool create) {
        if (data_) return nullptr;
        data_ = map(path, bytes, create);
        if (!data_) close();
        return data_;
    }
    void close() {
        release();
        data_ = nullptr;
    }
};
}
