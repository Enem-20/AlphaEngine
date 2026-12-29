#pragma once

#include <Alpha/Engine/detail/AssetTransfers.hpp>
#include <Alpha/Engine/detail/StreamModels.hpp>

namespace Alpha::Engine {

enum class AssetState : unsigned char { Unknown, Queued, Loading, Ready, Failed, Full };

namespace detail {
// Requests describe the working set for this frame. Hold no copy of the
// catalogue, paths, geometry or pixels. Equal priorities favour stable data.
template<unsigned Capacity>
class AssetRequests {
    static_assert(Capacity);
    struct Entry {
        unsigned key{}, priority{};
        AssetState state{};
    };
    // One extra request record lets a newly visible high-priority key
    // challenge the current working set, even with a single resident slot.
    // It never reserves decoded data or starts I/O beyond Capacity.
    Entry entries_[Capacity + 1];
    Entry* loading_{};
    bool cancelling_{};

    Entry* victim(unsigned& count) {
        Entry* lowest{};
        for (auto& item : entries_)
            if (item.state == AssetState::Ready) {
                ++count;
                if (!lowest || item.priority < lowest->priority) lowest = &item;
            }
        return lowest;
    }
    Entry* next() {
        Entry* best{};
        for (auto& item : entries_)
            if (item.state == AssetState::Queued && item.priority && (!best || item.priority > best->priority))
                best = &item;
        return best;
    }
    void step(auto& transfers, std::span<const WorldAsset> files, AssetFrame& frame, bool interrupt) {
        auto* best = next();
        if (loading_) {
            auto& item = *loading_;
            cancelling_ |= interrupt || !item.priority || (best && best->priority > item.priority);
            ++frame.count;
            auto done = transfers.poll(item.key, cancelling_);
            if (done && !*done) return;
            if (!done) transfers.finish();
            if (!done || cancelling_) {
                transfers.release(item.key);
                item.state = cancelling_ ? AssetState::Queued : AssetState::Failed;
            } else item.state = AssetState::Ready;
            loading_ = nullptr;
            cancelling_ = false;
        }
        if (interrupt) return;
        best = next();
        while (frame.available()) {
            unsigned resident{};
            auto* old = victim(resident);
            const bool needRoom = best && (resident >= Capacity || !transfers.fits(files[best->key]));
            if (old && (!old->priority || (needRoom && old->priority < best->priority))) {
                ++frame.count;
                transfers.release(old->key);
                *old = {};
                continue;
            }
            if (!best || needRoom) return;
            ++frame.count;
            if (!transfers.begin(best->key)) best->state = AssetState::Failed;
            else {
                best->state = AssetState::Loading;
                loading_ = best;
            }
            return;
        }
    }

public:
    AssetState status(unsigned key) const {
        for (const auto& item : entries_)
            if (item.key == key && item.state != AssetState::Unknown) return item.state;
        return AssetState::Unknown;
    }
    AssetState request(unsigned key, unsigned priority) {
        Entry* slot{};
        Entry* spare{};
        for (auto& item : entries_) {
            if (item.state == AssetState::Unknown) slot = &item;
            else if (item.key == key) {
                if (priority > item.priority) item.priority = priority;
                return item.state;
            } else if ((item.state == AssetState::Queued || item.state == AssetState::Failed) &&
                       item.priority < priority && (!spare || item.priority < spare->priority)) {
                spare = &item;
            }
        }
        if (!slot) slot = spare;
        if (!slot) return AssetState::Full;
        *slot = {key, priority, AssetState::Queued};
        return slot->state;
    }
    bool busy() const { return loading_; }
    void expire() {
        for (auto& item : entries_) {
            if (!item.priority && (item.state == AssetState::Queued || item.state == AssetState::Failed)) item = {};
            else item.priority = 0;
        }
    }
    void update(auto& transfers, std::span<const WorldAsset> files, AssetWork work, bool interrupt = false) {
        AssetFrame frame(work);
        step(transfers, files, frame, interrupt);
        expire();
        transfers.operations(frame.count);
    }
    // Required data always wins. A cancellation drains in update(), without
    // ever starting a second read against the same transfer storage.
    bool makeRoom(auto& transfers, const WorldAsset& file, AssetFrame& frame) {
        if (loading_) return false;
        while (!transfers.fits(file)) {
            unsigned resident{};
            auto* old = victim(resident);
            if (!old) break;
            if (!frame.available()) return false;
            ++frame.count;
            transfers.release(old->key);
            *old = {};
        }
        return frame.available();
    }
    void report(WorldAssetUsage& usage) const {
        for (const auto& item : entries_) {
            if (item.state == AssetState::Ready) ++usage.details;
            if (item.state == AssetState::Queued || item.state == AssetState::Loading) ++usage.waiting;
        }
    }
    void close(auto& transfers) {
        if (loading_) transfers.finish();
        for (auto& item : entries_) {
            if (item.state == AssetState::Ready || item.state == AssetState::Loading)
                transfers.release(item.key);
            item = {};
        }
        loading_ = nullptr;
        cancelling_ = false;
    }
};
} // namespace detail

// Submit each wanted path before update(). The immutable table and path
// strings must outlive close(). Ready assets use the normal runtime cache.
template<class RuntimeType, unsigned Capacity = 8, class Loader = detail::StreamModels<RuntimeType>>
class AssetStream {
    detail::AssetTransfers<Loader> transfers_;
    detail::AssetRequests<Capacity> requests_;
    WorldAssetPlan plan_{};

public:
    AssetStream() = default;
    AssetStream(const AssetStream&) = delete;
    AssetStream& operator=(const AssetStream&) = delete;
    ~AssetStream() { close(); }
    [[nodiscard]] Status open(RuntimeType& runtime, std::span<const WorldAsset> files, unsigned ram, unsigned vram,
                              AssetWork work = {}) {
        if (!plan_.assets.empty()) return fail("Asset stream already open");
        plan_ = {files, {}, {}, ram, vram, work};
        if (auto result = transfers_.open(runtime, plan_); !result) {
            plan_ = {};
            return result;
        }
        for (const auto& item : files)
            if (!transfers_.fits(item)) {
                close();
                return fail("A single asset exceeds stream budget");
            }
        return {};
    }
    AssetState request(const char* path, unsigned priority = 1) {
        const auto key = detail::assetKey(plan_.assets, path);
        return key == ~0u || !priority ? AssetState::Unknown : requests_.request(key, priority);
    }
    AssetState status(const char* path) const { return requests_.status(detail::assetKey(plan_.assets, path)); }
    void update() { requests_.update(transfers_, plan_.assets, plan_.work); }
    WorldAssetUsage usage() const {
        auto report = transfers_.usage();
        requests_.report(report);
        return report;
    }
    void close() {
        requests_.close(transfers_);
        transfers_.close();
        plan_ = {};
    }
};
} // namespace Alpha::Engine
