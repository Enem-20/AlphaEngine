#pragma once

#include <Alpha/Contracts/Window.hpp>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <new>
#include <span>
#include <string_view>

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
class DebugStream {
  public:
    static constexpr unsigned maxWidth = 1920, maxHeight = 1080;

  private:
    using Path = std::filesystem::path;
    using Index = std::atomic<unsigned>;
    static_assert(Index::is_always_lock_free);
    static constexpr unsigned signature = 0x41445301, fresh = 4, capacity = 512;
    struct Frame {
        unsigned width, height;
        std::uint8_t pixels[maxWidth * maxHeight * 4];
    };
    struct Event {
        InputEventType type;
        Key key;
        KeyModifier modifiers;
        MouseButton button;
        std::uint8_t clicks, repeat;
        char32_t character;
        float x, y, dx, dy, wx, wy;
        std::uint8_t length;
        char text[255];
    };
    struct Shared {
        Index version{}, middle{1};
        unsigned front{0}, back{2};
        alignas(64) Index sent{}, reset{};
        alignas(64) Index received{};
        Event events[capacity];
        Frame frames[3];
    };
    Shared* shared_{};
    bool owner_{};
#if defined(_WIN32)
    HANDLE file_{INVALID_HANDLE_VALUE};

    Shared* map(const Path& path, bool create) {
        const auto flags = FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_OPEN_REPARSE_POINT |
                           (create ? FILE_FLAG_DELETE_ON_CLOSE : 0);
        file_ = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE |
                            FILE_SHARE_DELETE, nullptr, create ? CREATE_NEW : OPEN_EXISTING, flags, nullptr);
        if (file_ == INVALID_HANDLE_VALUE) return nullptr;
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(file_, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) ||
            (!create && (info.nFileSizeHigh || info.nFileSizeLow != sizeof(Shared)))) return nullptr;
        auto mapping = CreateFileMappingW(file_, nullptr, PAGE_READWRITE, 0, sizeof(Shared), nullptr);
        if (!mapping) return nullptr;
        auto* data = MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared));
        CloseHandle(mapping);
        return static_cast<Shared*>(data);
    }
    void unmap() {
        if (shared_) UnmapViewOfFile(shared_);
        if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
        file_ = INVALID_HANDLE_VALUE;
    }
#else
    Path path_;

    Shared* map(const Path& path, bool create) {
        const int fd = ::open(path.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK |
                              (create ? O_CREAT | O_EXCL : 0), 0600);
        if (fd < 0) return nullptr;
        if (create) path_ = path;
        struct stat info{};
        void* data = MAP_FAILED;
#if defined(__linux__)
        const bool sized = !create || !posix_fallocate(fd, 0, sizeof(Shared));
#else
        const bool sized = !create || !ftruncate(fd, sizeof(Shared));
#endif
        if (sized && !fstat(fd, &info) &&
            S_ISREG(info.st_mode) && info.st_size == sizeof(Shared))
            data = mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        ::close(fd);
        if (data != MAP_FAILED) madvise(data, offsetof(Shared, frames), MADV_RANDOM);
        return data == MAP_FAILED ? nullptr : static_cast<Shared*>(data);
    }
    void unmap() {
        if (shared_) munmap(shared_, sizeof(Shared));
        if (!path_.empty()) ::unlink(path_.c_str());
        path_.clear();
    }
#endif
    Status open(const Path& folder, bool create) {
        if (shared_ || folder.empty()) return fail("Invalid debug stream session");
        shared_ = map(folder / "game.stream", create);
        if (create && shared_) {
            owner_ = true;
            ::new (shared_) Shared;
            shared_->version.store(signature, std::memory_order_release);
        }
        if (active()) return {};
        close();
        return fail(create ? "Cannot create game stream" : "Cannot connect to game stream");
    }
    static bool valid(unsigned w, unsigned h) {
        return w && h && w <= maxWidth && h <= maxHeight;
    }

  public:
    DebugStream() = default;
    DebugStream(const DebugStream&) = delete;
    DebugStream& operator=(const DebugStream&) = delete;
    ~DebugStream() { close(); }

    static Path location() {
#if defined(_WIN32)
        if (const auto* value = _wgetenv(L"ALPHA_GAME_VIEW")) return Path(value);
#else
        if (const auto* value = std::getenv("ALPHA_GAME_VIEW"))
            return Path(std::u8string_view(reinterpret_cast<const char8_t*>(value)));
#endif
        return {};
    }
    Status create(const Path& folder) { return open(folder, true); }
    Status connect(const Path& folder) { return open(folder, false); }
    bool active() const {
        return shared_ && shared_->version.load(std::memory_order_acquire) == signature;
    }
    void close() {
        if (owner_) shared_->version.store(0, std::memory_order_release);
        unmap();
        shared_ = nullptr;
        owner_ = false;
    }
    bool write(const std::uint8_t* rgba, unsigned w, unsigned h, bool bottomUp) {
        if (owner_ || !active() || !rgba || !valid(w, h)) return false;
        const auto index = shared_->back;
        if (index >= 3) return false;
        auto& frame = shared_->frames[index];
        frame.width = w;
        frame.height = h;
        const unsigned row = w * 4;
        if (bottomUp) {
            for (unsigned y = 0; y < h; ++y)
                std::memcpy(frame.pixels + y * row, rgba + (h - y - 1) * row, row);
        } else std::memcpy(frame.pixels, rgba, row * h);
        shared_->back = shared_->middle.exchange(index | fresh, std::memory_order_acq_rel) & ~fresh;
        return true;
    }
    bool read(std::span<const std::uint8_t>& rgba, unsigned& w, unsigned& h) {
        if (!owner_ || !active() || !(shared_->middle.load(std::memory_order_acquire) & fresh)) return false;
        const auto index = shared_->middle.exchange(shared_->front, std::memory_order_acq_rel) & ~fresh;
        if (index >= 3) return false;
        shared_->front = index;
        const auto& frame = shared_->frames[index];
        const auto width = frame.width, height = frame.height;
        if (!valid(width, height)) return false;
        w = width;
        h = height;
        rgba = {frame.pixels, w * h * 4};
        return true;
    }
    void send(const InputEvent& event) {
        if (!owner_ || !active() || event.type == InputEventType::FileDrop ||
            shared_->reset.load(std::memory_order_acquire)) return;
        const auto sent = shared_->sent.load(std::memory_order_relaxed);
        if (sent - shared_->received.load(std::memory_order_acquire) >= capacity) {
            shared_->reset.store(1, std::memory_order_release);
            return;
        }
        auto& item = shared_->events[sent % capacity];
        item = {event.type, event.key, event.modifiers, event.button, event.clicks, event.repeat, event.character,
                event.x, event.y, event.deltaX, event.deltaY, event.wheelX, event.wheelY, 0, {}};
        if (!event.text.empty()) {
            auto size = std::min(event.text.size(), sizeof(item.text));
            while (size < event.text.size() && size && (event.text[size] & 0xc0) == 0x80) --size;
            item.length = static_cast<std::uint8_t>(size);
            std::memcpy(item.text, event.text.data(), size);
        }
        shared_->sent.store(sent + 1, std::memory_order_release);
    }
    bool receive(InputEvent& event) {
        if (owner_ || !active()) return false;
        if (shared_->reset.load(std::memory_order_acquire)) {
            shared_->received.store(shared_->sent.load(std::memory_order_acquire), std::memory_order_release);
            shared_->reset.store(0, std::memory_order_release);
            event = {};
            event.type = InputEventType::FocusLost;
            return true;
        }
        const auto pos = shared_->received.load(std::memory_order_relaxed);
        if (pos == shared_->sent.load(std::memory_order_acquire)) return false;
        const auto& item = shared_->events[pos % capacity];
        event = {item.type, item.key, item.modifiers, item.button, item.clicks, bool(item.repeat), item.character,
                 item.x, item.y, item.dx, item.dy, item.wx, item.wy, std::string(item.text, item.length)};
        shared_->received.store(pos + 1, std::memory_order_release);
        return true;
    }
};
}
