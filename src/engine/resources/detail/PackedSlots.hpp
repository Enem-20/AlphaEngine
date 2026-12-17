#pragma once

#include <Alpha/Engine/GameSlot.hpp>
#include <Alpha/Engine/GameResources.hpp>

namespace Alpha::Engine::detail {

class PackedSlots {
    char slot_[12]{};
    const char* path_;
    unsigned prefix_{};

    explicit PackedSlots(char kind, const char* key) : path_(key) {
        if (kind == 'S' && GameSlot::valid(key)) return;
        auto hash = 14695981039346656037ull;
        for (auto p = key; *p; ++p) hash = (hash ^ static_cast<unsigned char>(*p)) * 1099511628211ull;
        slot_[0] = kind;
        for (unsigned i = 1; i < sizeof(slot_) - 1; ++i, hash >>= 5)
            slot_[i] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"[hash & 31];
        const auto length = std::strlen(key);
        prefix_ = length < GameSlot::capacity ? 5u + unsigned(length) : GameSlot::capacity;
    }

    const char* name() const { return prefix_ ? slot_ : path_; }

    Status verify(const void* data, unsigned size) const {
        const bool keyed = size >= 4 && !std::memcmp(data, "APK3", 4);
        if (keyed != (prefix_ != 0) ||
            (keyed && (size <= prefix_ || std::memcmp(static_cast<const char*>(data) + 4, path_, prefix_ - 4))))
            return fail("Save slot belongs to a different path");
        return {};
    }

    Status write(auto& fn, unsigned required = 1) const {
        if (prefix_ >= GameSlot::capacity) return fail("Game path too long");
        if (!required || required > GameSlot::maxCapacity - prefix_)
            return fail("Save exceeds memory card capacity");
        return GameSlot::encodeSized(name(), required + prefix_, [&](void* data, unsigned capacity) -> Result<unsigned> {
            auto* bytes = static_cast<unsigned char*>(data);
            if (prefix_) {
                std::memcpy(bytes, "APK3", 4);
                std::memcpy(bytes + 4, path_, prefix_ - 4);
            }
            auto size = fn(bytes + prefix_, capacity - prefix_);
            if (!size) return fail(size.error());
            if (!*size || *size > capacity - prefix_) return fail("Invalid save size");
            return *size + prefix_;
        }, [&](const void* data, unsigned size) { return verify(data, size); });
    }

    template<bool AllowMissing>
    Result<bool> read(auto& fn) const {
        bool found = false;
        auto status = GameSlot::decode<AllowMissing>(name(), [&](const void* data, unsigned size) -> Status {
            if (auto valid = verify(data, size); !valid) return valid;
            found = true;
            return fn(static_cast<const unsigned char*>(data) + prefix_, size - prefix_);
        });
        if (!status) return fail(status.error());
        return found;
    }

public:
    static Status encode(const auto& path, auto&& fn) {
        return resourcePath<true>(path, [&](const char* key) { return PackedSlots('S', key).write(fn); });
    }

    static Status encode(const auto& path, unsigned requiredBytes, auto&& fn) {
        return resourcePath<true>(path, [&](const char* key) { return PackedSlots('S', key).write(fn, requiredBytes); });
    }

    static Status decode(const auto& path, auto&& fn) {
        return resourcePath<true>(path, [&](const char* key) -> Status {
            auto found = PackedSlots('S', key).read<false>(fn);
            if (!found) return fail(found.error());
            return {};
        });
    }

    static Status writeResource(const char* key, auto&& fn) {
        return PackedSlots('R', key).write(fn);
    }

    static Result<bool> readResource(const char* key, auto&& fn) {
        return PackedSlots('R', key).read<true>(fn);
    }
};

}
