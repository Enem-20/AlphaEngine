#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <span>
#include <type_traits>

namespace Alpha::Engine::Render::vulkan {

// One mirror per reusable frame slot. Never read host-visible GPU memory.
// The caller supplies the exact packed layout, including the index tail.
class InstanceUpload {
    static constexpr std::size_t limit = 4u << 20;
    std::unique_ptr<std::byte[]> mirror_;
    std::size_t capacity_{}, valid_{}, written_{};
    unsigned bypass_{};

    template<class T>
    static bool matches(const std::byte* src, const T& value) noexcept {
        if constexpr (sizeof(T) > 64 && sizeof(T) % sizeof(std::uint64_t) == 0) {
            using Words = std::array<std::uint64_t, sizeof(T) / sizeof(std::uint64_t)>;
            const auto next = std::bit_cast<Words>(value);
            Words prev;
            std::memcpy(prev.data(), src, sizeof(T));
            std::uint64_t diff{};
            for (std::size_t i = 0; i < prev.size(); ++i) diff |= prev[i] ^ next[i];
            return diff == 0;
        } else return std::memcmp(src, &value, sizeof(T)) == 0;
    }

public:
    void invalidate() noexcept { valid_ = bypass_ = 0; }
    std::size_t written() const noexcept { return written_; }

    template<class Item, class Pack>
        requires std::is_trivially_copyable_v<Item> &&
                 std::is_same_v<std::invoke_result_t<Pack&, std::size_t>, Item>
    void update(std::byte* dest, std::size_t count, std::span<const std::uint32_t> indices, Pack pack) {
        const auto tail = count * sizeof(Item);
        const auto bytes = tail + indices.size_bytes();
        if (bytes > limit || count < 512 || bypass_) {
            if (bypass_) --bypass_;
            valid_ = 0;
            written_ = bytes;
            for (std::size_t i = 0; i != count; ++i) {
                const auto value = pack(i);
                std::memcpy(dest + i * sizeof(Item), &value, sizeof(Item));
            }
            if (!indices.empty()) std::memcpy(dest + tail, indices.data(), indices.size_bytes());
            return;
        }
        if (bytes > capacity_) {
            capacity_ = std::min(limit, std::max(bytes, capacity_ + capacity_ / 2));
            mirror_ = std::make_unique_for_overwrite<std::byte[]>(capacity_);
            valid_ = 0;
        }
        auto* previous = mirror_.get();
        if (valid_ != bytes) {
            for (std::size_t i = 0; i != count; ++i) {
                const auto value = pack(i);
                std::memcpy(previous + i * sizeof(Item), &value, sizeof(Item));
            }
            if (!indices.empty()) std::memcpy(previous + tail, indices.data(), indices.size_bytes());
            std::memcpy(dest, previous, bytes);
            valid_ = written_ = bytes;
            return;
        }
        written_ = 0;
        for (std::size_t i = 0; i != count; ++i) {
            const auto value = pack(i);
            const auto offset = i * sizeof(Item);
            if (matches(previous + offset, value)) continue;
            std::memcpy(previous + offset, &value, sizeof(Item));
            std::memcpy(dest + offset, &value, sizeof(Item));
            written_ += sizeof(Item);
        }
        if (!indices.empty() && std::memcmp(previous + tail, indices.data(), indices.size_bytes())) {
            std::memcpy(previous + tail, indices.data(), indices.size_bytes());
            std::memcpy(dest + tail, indices.data(), indices.size_bytes());
            written_ += indices.size_bytes();
        }
        // Stream animated batches directly for the next few uses of this slot.
        if (written_ > bytes / 2) bypass_ = 30;
    }
};

}
