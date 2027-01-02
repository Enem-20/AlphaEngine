#pragma once

#include <Alpha/Engine/FrameProfiler.hpp>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <new>
#include <vector>

namespace Editor {
// Watch only C++ requests linked through the editor's --wrap hooks. The
// owner is a copy of the current profiling label, never a module pointer.
// Neither tracking nor cross-thread retirement may allocate under the lock.
class ProfileHeap {
    using Sample = Alpha::Engine::FrameProfiler::Sample;
public:
    struct Totals {
        std::uint64_t bytes{}, calls{}, omitted{};
    };
    struct Owner {
        Sample zone;
        Totals held;
    };
    struct Snapshot {
        Totals held;
        std::vector<Owner> owners;
    };

private:
    static constexpr unsigned capacity = 65536, ownerLimit = 512;
    struct Entry {
        void* pointer{};
        std::size_t bytes{};
        unsigned owner{}, next{};
    };
    struct Store {
        // Index zero is the end marker for both bucket and free lists.
        Entry entries[capacity + 1]{};
        unsigned buckets[capacity]{};
        Owner owners[ownerLimit]{};
        unsigned count{}, next{1}, free{};
        Totals held;

        unsigned owner(const Sample& sample) {
            for (unsigned i = 0; i < count; ++i)
                if (std::string_view(owners[i].zone.name) == sample.name &&
                    std::string_view(owners[i].zone.phase) == sample.phase) return i;
            if (count == ownerLimit) return ownerLimit;
            owners[count].zone = sample;
            return count++;
        }
        void update(void* pointer, std::size_t size, const Sample* sample) {
            const auto bits = reinterpret_cast<std::uintptr_t>(pointer) >> 3;
            auto& bucket = buckets[(bits ^ (bits >> 16)) & (capacity - 1)];
            // An address may be reused after an unobserved free in a DLL.
            for (auto* link = &bucket; *link; link = &entries[*link].next) {
                const auto index = *link;
                auto& entry = entries[index];
                if (entry.pointer != pointer) continue;
                *link = entry.next;
                auto& zone = owners[entry.owner].held;
                --zone.calls;
                --held.calls;
                zone.bytes -= entry.bytes;
                held.bytes -= entry.bytes;
                entry.next = free;
                free = index;
                break;
            }
            if (!sample) return;
            const auto group = owner(*sample);
            if (group == ownerLimit || (!free && next > capacity)) {
                ++held.omitted;
                return;
            }
            const unsigned index = free ? free : next++;
            if (free) free = entries[free].next;
            entries[index] = {pointer, size, group, bucket};
            bucket = index;
            ++held.calls;
            held.bytes += size;
            ++owners[group].held.calls;
            owners[group].held.bytes += size;
        }
    };
    inline static std::atomic<Store*> active_{};
    inline static std::mutex lock_;

public:
    static bool watching() noexcept { return active_.load(std::memory_order_relaxed) != nullptr; }
    static bool start() {
        if (watching()) return true;
        auto* store = new (std::nothrow) Store;
        if (!store) return false;
        Store* empty{};
        if (!active_.compare_exchange_strong(empty, store)) delete store;
        return true;
    }
    static void stop() {
        Store* old{};
        {
            std::lock_guard lock(lock_);
            old = active_.exchange(nullptr);
        }
        delete old;
    }
    static void update(void* pointer, std::size_t size, bool allocated) noexcept {
        auto* store = active_.load(std::memory_order_acquire);
        if (!store || !pointer) return;
        const auto* sample = allocated ? Alpha::Engine::FrameProfiler::allocationZone() : nullptr;
        std::lock_guard lock(lock_);
        if (store == active_.load(std::memory_order_relaxed)) store->update(pointer, size, sample);
    }
    static Totals totals() {
        std::lock_guard lock(lock_);
        if (auto* store = active_.load()) return store->held;
        return {};
    }
    static Snapshot snapshot() {
        Snapshot out;
        out.owners.reserve(ownerLimit);
        std::lock_guard lock(lock_);
        if (auto* store = active_.load()) {
            out.held = store->held;
            out.owners.assign(store->owners, store->owners + store->count);
        }
        return out;
    }
};

// Owners retain their index for the lifetime of a watch. Compare the same
// phase/name after repeated actions, even if all blocks were briefly freed.
class ProfileGrowth {
    struct State {
        ProfileHeap::Totals baseline, previous;
        unsigned streak{};
    };
    std::vector<State> states_;
    unsigned samples_{};
public:
    struct Row {
        ProfileHeap::Owner owner;
        std::uint64_t growth{};
        unsigned streak{};
    };
    std::vector<Row> rows;
    unsigned samples() const { return samples_; }
    void mark(const ProfileHeap::Snapshot& snapshot) {
        rows.clear();
        states_.resize(snapshot.owners.size());
        for (std::size_t i = 0; i < states_.size(); ++i) {
            auto& state = states_[i];
            const auto& owner = snapshot.owners[i];
            if (!samples_) state.baseline = owner.held;
            state.streak = samples_ && owner.held.bytes > state.previous.bytes ? state.streak + 1 : 0;
            state.previous = owner.held;
            if (owner.held.bytes > state.baseline.bytes)
                rows.push_back({owner, owner.held.bytes - state.baseline.bytes, state.streak});
        }
        ++samples_;
        std::ranges::sort(rows, [](const auto& a, const auto& b) {
            if (a.streak != b.streak) return a.streak > b.streak;
            return a.growth > b.growth;
        });
    }
};
}
