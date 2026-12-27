#pragma once

#include <Alpha/Contracts/DiscLocation.hpp>
#include <algorithm>

namespace Alpha::Engine::detail {
struct DiscReadWindow {
    static constexpr unsigned sectorBytes = DiscLocation::sectorBytes;
    static constexpr unsigned directoryCapacity = 4, dataCapacity = 6;

    explicit DiscReadWindow(unsigned sectors) noexcept : sectors_(sectors) {}

    bool beginDirectory(auto submit) {
        return sectors_ && submit(std::min(sectors_, directoryCapacity), storage_);
    }

    void directoryReady() { verified_ = directoryLoaded; }

    const unsigned char* read(unsigned sector, auto fetch, auto valid) {
        if (sector >= sectors_) return nullptr;
        const bool directory = sector < directoryCapacity;
        unsigned slot;
        if (directory) {
            if (!(verified_ & directoryMask) && !fetch(0, std::min(sectors_, directoryCapacity), storage_))
                return single(sector, fetch, valid);
            slot = sector;
        } else {
            if (sector - first_ >= count_) {
                verified_ &= directoryMask;
                first_ = sector;
                count_ = std::min(sectors_ - sector, dataCapacity);
                if (!fetch(first_, count_, storage_ + directoryCapacity * sectorBytes)) {
                    const bool retry = count_ > 1;
                    count_ = 0;
                    return retry ? single(sector, fetch, valid) : nullptr;
                }
            }
            slot = directoryCapacity + (sector - first_);
        }
        auto* data = storage_ + sectorBytes * slot;
        const auto bit = 1u << slot;
        if (!(verified_ & bit)) {
            if (!valid(data)) {
                if (directory) verified_ &= ~directoryMask;
                else count_ = 0;
                return nullptr;
            }
            verified_ |= bit;
        }
        return data;
    }

private:
    const unsigned char* single(unsigned sector, auto fetch, auto valid) {
        count_ = 0;
        verified_ &= directoryMask;
        auto* data = storage_ + directoryCapacity * sectorBytes;
        return fetch(sector, 1, data) && valid(data) ? data : nullptr;
    }

    static constexpr unsigned directoryLoaded = 1u << 31;
    static constexpr unsigned directoryMask = directoryLoaded | ((1u << directoryCapacity) - 1);
    static_assert(directoryCapacity + dataCapacity < 32);
    unsigned sectors_, first_{}, count_{}, verified_{};
    alignas(4) unsigned char storage_[sectorBytes * (directoryCapacity + dataCapacity)];
};
}
