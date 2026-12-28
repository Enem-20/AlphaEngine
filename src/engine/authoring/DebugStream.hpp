#pragma once

#include "DebugMapping.hpp"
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

namespace Alpha::Engine::Authoring {
class DebugStream {
  public:
    static constexpr unsigned maxWidth = 1920, maxHeight = 1080;

  private:
    using Path = std::filesystem::path;
    using Index = std::atomic<unsigned>;
    static_assert(Index::is_always_lock_free);
    static constexpr unsigned signature = 0x41445302, fresh = 4, capacity = 512, chunk = 256;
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
        unsigned length;
    };
    struct Shared {
        Index version{}, middle{1};
        unsigned front{0}, back{2};
        alignas(64) Index sent{}, reset{};
        alignas(64) Index received{};
        Event events[capacity];
        char text[capacity * chunk];
        Frame frames[3];
    };
    DebugMapping mapping_;
    Shared* shared_{};
    bool owner_{};

    static unsigned slots(std::size_t bytes) {
        return bytes ? 1u + unsigned((bytes - 1) / chunk) : 1u;
    }
    Status open(const Path& folder, bool create) {
        if (shared_ || folder.empty()) return fail("Invalid debug stream session");
        shared_ = static_cast<Shared*>(mapping_.open(folder / "game.stream", sizeof(Shared), create));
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
        mapping_.close();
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
        const auto size = event.text.size();
        if (size > sizeof(shared_->text) ||
            sent - shared_->received.load(std::memory_order_acquire) > capacity - slots(size)) {
            shared_->reset.store(1, std::memory_order_release);
            return;
        }
        auto& item = shared_->events[sent % capacity];
        item = {event.type, event.key, event.modifiers, event.button, event.clicks, event.repeat, event.character,
                event.x, event.y, event.deltaX, event.deltaY, event.wheelX, event.wheelY, unsigned(size)};
        if (size) {
            const auto offset = (sent % capacity) * chunk;
            const auto first = std::min(size, sizeof(shared_->text) - offset);
            std::memcpy(shared_->text + offset, event.text.data(), first);
            if (first < size) std::memcpy(shared_->text, event.text.data() + first, size - first);
        }
        shared_->sent.store(sent + slots(size), std::memory_order_release);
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
        const auto sent = shared_->sent.load(std::memory_order_acquire);
        if (pos == sent) return false;
        const auto item = shared_->events[pos % capacity];
        if (item.length > sizeof(shared_->text) || slots(item.length) > sent - pos) {
            shared_->received.store(sent, std::memory_order_release);
            event = {.type = InputEventType::FocusLost};
            return true;
        }
        event = {item.type, item.key, item.modifiers, item.button, item.clicks, bool(item.repeat), item.character,
                 item.x, item.y, item.dx, item.dy, item.wx, item.wy, {}};
        if (item.length) {
            const auto offset = (pos % capacity) * chunk;
            const auto first = std::min<std::size_t>(item.length, sizeof(shared_->text) - offset);
            event.text.reserve(item.length);
            event.text.assign(shared_->text + offset, first);
            if (first < item.length) event.text.append(shared_->text, item.length - first);
        }
        shared_->received.store(pos + slots(item.length), std::memory_order_release);
        return true;
    }
};
}
