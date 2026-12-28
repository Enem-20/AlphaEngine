#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/detail/WorldReader.hpp>

namespace Alpha::Engine {

struct WorldRegion {
    const char* path{};
    Vec3 center{};
    float loadRadius{}, keepRadius{};
};

// Hooks run on the game thread. A failed enter must roll back its own partial work.
// The supplied span remains valid until leave returns.
struct RegionHooks {
    void* context{};
    Status (*enter)(void*, unsigned, std::span<const unsigned char>){};
    void (*leave)(void*, unsigned){};
    // Failure keeps the region live. A scene shutdown skips this callback.
    Status (*retire)(void*, unsigned){};
};

struct StreamUsage {
    unsigned resident{}, used{}, peak{}, budget{}, loaded{}, evicted{}, cancelled{};
    bool pending{};
    unsigned available() const { return budget - used; }
};

// Optional second stage after a chunk has passed its checksum. prepare() can
// span many ticks. It must drain an outstanding job when cancellation is set.
struct RegionPreparation {
    void* context;
    bool (*fits)(void*, unsigned, std::span<const unsigned>);
    Result<bool> (*prepare)(void*, unsigned, bool);
    void (*rollback)(void*, unsigned);
};

namespace detail {
inline bool validRegionPoint(Vec3 p) {
    return p.x >= -1.e18f && p.x <= 1.e18f && p.y >= -1.e18f && p.y <= 1.e18f &&
           p.z >= -1.e18f && p.z <= 1.e18f;
}

inline bool validRegion(const WorldRegion& region) {
    if (!(region.loadRadius > 0 && region.keepRadius >= region.loadRadius && region.keepRadius <= 1.e18f))
        return false;
    if (!validRegionPoint(region.center) || !region.path) return false;
    for (auto begin = region.path, s = begin; ; ++s) {
        if (*s == '\\' || *s == ':') return false;
        if (*s && *s != '/') continue;
        if (s == begin || *begin == '.') return false;
        if (!*s) return true;
        begin = s + 1;
    }
}

// Keep a bounded, closest-first list, with a stable tie-break by manifest order.
template<unsigned N> class RegionSelection {
    struct Candidate { unsigned index; float distance; };
    Candidate near_[N];
    unsigned count_{};
public:
    void update(std::span<const WorldRegion> regions, std::span<const Vec3> eyes, const RegionRecord* records, unsigned budget,
                auto resident, const RegionPreparation* preparation = nullptr) {
        count_ = 0;
        auto distance = [&](unsigned i) {
            const auto& region = regions[i];
            float d = 3.4e38f;
            for (auto eye : eyes) {
                const float x = region.center.x - eye.x, y = region.center.y - eye.y, z = region.center.z - eye.z;
                const float value = x*x + y*y + z*z;
                if (value < d) d = value;
            }
            if (d > region.keepRadius * region.keepRadius || (d > region.loadRadius * region.loadRadius && !resident(i)))
                return -1.f;
            return d;
        };
        for (unsigned i = 0; i < regions.size(); ++i) {
            const float d = distance(i);
            if (d < 0) continue;
            unsigned pos = count_;
            while (pos && near_[pos - 1].distance > d) {
                if (pos < N) near_[pos] = near_[pos - 1];
                --pos;
            }
            if (pos < N) near_[pos] = {i, d};
            if (count_ < N) ++count_;
        }
        unsigned kept{}, accepted[N];
        auto fits = [&](unsigned id) {
            return !preparation || preparation->fits(preparation->context, id, {accepted, kept});
        };
        for (unsigned i = 0; i < count_; ++i) {
            const auto bytes = records[near_[i].index].allocation();
            if (bytes > budget || !fits(near_[i].index)) continue;
            accepted[kept] = near_[i].index;
            near_[kept++] = near_[i];
            budget -= bytes;
        }
        const bool full = count_ == N;
        count_ = kept;
        // Only rescan under memory pressure. A skipped large neighbour must not
        // starve smaller regions which still fit the remaining slot and budget.
        while (full && count_ < N && budget) {
            Candidate next{~0u, 0};
            for (unsigned i = 0; i < regions.size(); ++i) {
                if (records[i].allocation() > budget || contains(i)) continue;
                const auto d = distance(i);
                if (d >= 0 && (next.index == ~0u || d < next.distance) && fits(i)) next = {i, d};
            }
            if (next.index == ~0u) break;
            accepted[kept++] = next.index;
            near_[count_++] = next;
            budget -= records[next.index].allocation();
        }
    }
    unsigned count() const { return count_; }
    unsigned operator[](unsigned i) const { return near_[i].index; }
    bool contains(unsigned id) const {
        for (unsigned i = 0; i < count_; ++i) if (near_[i].index == id) return true;
        return false;
    }
};
}

// One in-flight read per stream bounds temporary storage even when the camera teleports.
// Slots describe the maximum simultaneous working set, not the size of the manifest.
template<unsigned Slots, class Reader = detail::WorldReader>
class WorldStream {
    static_assert(Slots > 0);
    static constexpr unsigned empty = ~0u;
    using Record = detail::RegionRecord;
    struct Slot {
        detail::RegionBuffer buffer;
        unsigned index{empty};
    } slots_[Slots];
    Reader reader_;
    detail::RegionBuffer index_;
    std::span<const WorldRegion> regions_;
    detail::RegionSelection<Slots> selected_;
    RegionHooks hooks_{};
    const RegionPreparation* preparation_{};
    StreamUsage usage_{};
    Vec3 last_{};
    unsigned observers_{};
    Slot* pending_{};
    bool dirty_{true}, busy_{}, preparing_{};

    struct UpdateGuard {
        bool& busy;
        explicit UpdateGuard(bool& b) : busy(b) { busy = true; }
        ~UpdateGuard() { busy = false; }
    };
    const Record* records() const { return reinterpret_cast<const Record*>(index_.data); }
    unsigned indexBytes() const { return unsigned(regions_.size()) * sizeof(Record); }
    void addBytes(unsigned bytes) {
        usage_.used += bytes;
        if (usage_.used > usage_.peak) usage_.peak = usage_.used;
    }
    void release(Slot& slot) {
        usage_.used -= records()[slot.index].allocation();
        slot.buffer.clear();
        slot.index = empty;
    }
    void leave(Slot& slot) {
        if (hooks_.leave) hooks_.leave(hooks_.context, slot.index);
        if (preparation_) preparation_->rollback(preparation_->context, slot.index);
        release(slot);
        --usage_.resident;
        ++usage_.evicted;
    }
    Status select(std::span<const Vec3> eyes) {
        selected_.update(
            regions_, eyes, records(), usage_.budget - indexBytes(), [&](unsigned id) { return !view(id).empty(); },
            preparation_);
        dirty_ = true;
        for (auto& slot : slots_) {
            if (&slot == pending_ || slot.index == empty || selected_.contains(slot.index)) continue;
            if (hooks_.retire)
                if (auto s = hooks_.retire(hooks_.context, slot.index); !s) return s;
            leave(slot);
        }
        last_ = eyes.front();
        observers_ = unsigned(eyes.size());
        dirty_ = false;
        return {};
    }
    Status complete() {
        auto& slot = *pending_;
        const auto& file = records()[slot.index];
        const bool cancelled = !selected_.contains(slot.index);
        auto result = preparing_ ? Result<bool>{true} : reader_.poll(file, slot.buffer.data);
        if (result && !*result) return {};
        if (!result) reader_.finish();
        if (result && preparation_ && (preparing_ || !cancelled)) {
            preparing_ = true;
            result = preparation_->prepare(preparation_->context, slot.index, cancelled);
            if (result && !*result) return {};
            if (!result || cancelled) preparation_->rollback(preparation_->context, slot.index);
            preparing_ = false;
        }
        usage_.pending = false;
        pending_ = nullptr;
        if (!result || cancelled) {
            release(slot);
            if (!cancelled) return fail(result.error());
            ++usage_.cancelled;
            return {};
        }
        if (hooks_.enter) {
            auto status = hooks_.enter(hooks_.context, slot.index, {slot.buffer.data, file.bytes});
            if (!status) {
                if (preparation_) preparation_->rollback(preparation_->context, slot.index);
                release(slot);
                return status;
            }
        }
        ++usage_.resident;
        ++usage_.loaded;
        return {};
    }

public:
    WorldStream() = default;
    WorldStream(const WorldStream&) = delete;
    WorldStream& operator=(const WorldStream&) = delete;
    ~WorldStream() { close(); }
    StreamUsage usage() const { return usage_; }

    // The manifest, paths and hook context must outlive this session. No file payloads
    // are allocated until update requests them.
    [[nodiscard]] Status open(auto& runtime, std::span<const WorldRegion> regions, RegionHooks hooks = {},
                              unsigned budget = GameLimits::streamBytes,
                              const RegionPreparation* preparation = nullptr) {
        if (busy_ || index_.data) return fail("World stream already open");
        if (preparation && (!preparation->fits || !preparation->prepare || !preparation->rollback))
            return fail("Incomplete streaming preparation hooks");
        if (!budget || budget > GameLimits::streamBytes || regions.empty() || regions.size() > budget / sizeof(Record))
            return fail("Invalid world stream budget or region count");
        for (const auto& entry : regions)
            if (!detail::validRegion(entry)) return fail("Invalid region path, center or radii");
        const unsigned bytes = unsigned(regions.size() * sizeof(Record));
        detail::RegionBuffer table;
        if (!table.allocate(bytes)) return fail("Cannot allocate region index");
        auto* files = reinterpret_cast<Record*>(table.data);
        for (unsigned i = 0; i < regions.size(); ++i) ::new (files + i) Record{};
        if (auto status = reader_.index(runtime, regions, files); !status) return status;
        for (unsigned i = 0; i < regions.size(); ++i)
            if (!files[i].bytes || files[i].allocation() > budget - bytes)
                return fail("Empty region or region exceeds stream budget");
        index_.data = table.data;
        table.data = nullptr;
        regions_ = regions;
        hooks_ = hooks;
        preparation_ = preparation;
        usage_ = {.budget = budget};
        addBytes(bytes);
        dirty_ = true;
        return {};
    }

    [[nodiscard]] Status update(auto& runtime, Vec3 eye) {
        return updateViews(runtime, {&eye, 1});
    }
    [[nodiscard]] Status updateViews(auto& runtime, std::span<const Vec3> eyes, bool changed = true) {
        if (busy_ || !index_.data) return fail("World stream unavailable");
        if (eyes.empty()) return fail("World stream needs an observer");
        for (auto eye : eyes) if (!detail::validRegionPoint(eye)) return fail("Invalid streaming position");
        UpdateGuard guard(busy_);
        const auto eye = eyes.front();
        if (dirty_ || observers_ != eyes.size() || (eyes.size() > 1 && changed) ||
            last_.x != eye.x || last_.y != eye.y || last_.z != eye.z)
            if (auto s = select(eyes); !s) return s;
        if (pending_) {
            if (auto status = complete(); !status || pending_) return status;
        }
        usage_.pending = false;
        if (usage_.resident == selected_.count()) return {};
        if constexpr (requires { reader_.available(); })
            if (!reader_.available()) {
                usage_.pending = true;
                return {};
            }
        for (unsigned j = 0; j < selected_.count(); ++j) {
            const auto index = selected_[j];
            if (!view(index).empty()) continue;
            const auto& record = records()[index];
            for (auto& slot : slots_) {
                if (slot.index != empty) continue;
                if (record.allocation() > usage_.available() || !slot.buffer.allocate(record.allocation()))
                    return fail("Region allocation failed");
                slot.index = index;
                addBytes(record.allocation());
                auto status = reader_.begin(runtime, regions_[index].path, record, slot.buffer.data);
                if (!status) {
                    release(slot);
                    return status;
                }
                pending_ = &slot;
                usage_.pending = true;
                return {};
            }
        }
        return {};
    }

    bool pending(unsigned id) const { return pending_ && pending_->index == id; }
    unsigned bytes(unsigned id) const {
        return id < regions_.size() && (pending(id) || !view(id).empty()) ? records()[id].allocation() : 0;
    }
    std::span<const unsigned char> view(unsigned id) const {
        if (id != empty)
            for (const auto& slot : slots_)
                if (slot.index == id && &slot != pending_) return {slot.buffer.data, records()[id].bytes};
        return {};
    }
    void each(auto&& visitor) const {
        for (const auto& slot : slots_)
            if (slot.index != empty && &slot != pending_)
                visitor(slot.index, std::span<const unsigned char>(slot.buffer.data, records()[slot.index].bytes));
    }
    void close() {
        if (!index_.data || busy_) return;
        UpdateGuard guard(busy_);
        if (pending_) {
            reader_.finish();
            if (preparing_) preparation_->rollback(preparation_->context, pending_->index);
            preparing_ = false;
            release(*pending_);
            pending_ = nullptr;
            usage_.pending = false;
            ++usage_.cancelled;
        }
        for (auto& slot : slots_) if (slot.index != empty) leave(slot);
        index_.clear();
        usage_.used = 0;
        usage_.pending = false;
        hooks_ = {};
        preparation_ = nullptr;
        regions_ = {};
    }
};

}
