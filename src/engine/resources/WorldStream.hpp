#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/FrameClock.hpp>
#include <Alpha/Engine/detail/WorldReader.hpp>
#include <cmath>

namespace Alpha::Engine {

struct WorldRegion {
    const char* path{};
    Vec3 center{};
    float loadRadius{}, keepRadius{};
};

// Distances are in scene units. A zero distance selects a scale from the map.
// Foreground and speculative regions share the same slots and memory limits.
struct WorldStreamPolicy {
    float lookAheadSeconds{0.5f};
    float maxDistance{}, teleportDistance{};
    unsigned short prefetchSlots{1}, transitionsPerFrame{2};
    unsigned microsecondsPerFrame{}; // Optional soft limit between operations.
#if !ALPHA_PS1
    unsigned prefetchBytes{}; // Aggregate forecast buffer allowance, zero shares the full stream budget.
#endif
};

// Build with WorldStream::predict(). A zero travel requests only the current view.
struct WorldObserver {
    Vec3 position{}, travel{};
#if !ALPHA_PS1
    // A distance cap can shorten the prediction interval for faster observers.
    float horizonFraction{1.f};
#endif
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
    unsigned prepared{}, hits{}, discarded{}, prefetchErrors{}, transitions{};
#if !ALPHA_PS1
    unsigned forecastRegions{}, forecastBytes{}; // Selected estimates, including reads not yet started.
#endif
    unsigned available() const { return budget - used; }
};

// Optional second stage after a chunk has passed its checksum. prepare() can
// span many ticks. It must drain an outstanding job when cancellation is set.
struct RegionPreparation {
    void* context;
    bool (*fits)(void*, unsigned, std::span<const unsigned>);
    Result<bool> (*prepare)(void*, unsigned, bool);
    void (*rollback)(void*, unsigned);
    // Called once per update, even without observer motion. Mandatory region
    // transitions and transfers take priority over optional detail requests.
    void (*tick)(void*, bool busy){};
    // Borrowed final selection, before retiring the old slots. Empty on close.
    void (*selected)(void*, std::span<const unsigned>){};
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

inline float lengthSquared(Vec3 v) { return v.x*v.x + v.y*v.y + v.z*v.z; }
inline Vec3 separation(Vec3 a, Vec3 b) { return {a.x-b.x, a.y-b.y, a.z-b.z}; }

// Keep the best N candidates in manifest order for ties. All observers' real
// positions outrank hysteresis, then the first intersections along their paths.
template<unsigned N> class RegionSelection {
    enum Priority : unsigned char { current, retained, forecast, outside };
    struct Candidate {
        unsigned index;
        float rank;
        Priority priority;
        bool before(const Candidate& other) const {
            return priority != other.priority ? priority < other.priority : rank < other.rank;
        }
    };
    Candidate near_[N];
    unsigned count_{}, required_{};

    static Candidate classify(unsigned i, const WorldRegion& region, unsigned count,
                              auto observer, auto resident, float reach) {
        const auto radius2 = region.loadRadius * region.loadRadius;
        const auto limit = region.loadRadius + reach;
        float nearest = 3.4e38f, arrival = 2.f;
        for (unsigned n = 0; n < count; ++n) {
            const auto& view = observer(n);
            const auto delta = separation(region.center, view.position);
            const auto d = lengthSquared(delta);
            if (d < nearest) nearest = d;
            if (!reach || nearest <= radius2 || d > limit*limit) continue;
            const auto v = view.travel;
            const auto forward = delta.x*v.x + delta.y*v.y + delta.z*v.z;
            if (!(forward > 0)) continue;
            const auto distance2 = lengthSquared(v);
            if (!(distance2 > 0)) continue;
            // The segment can cross several small regions even if its endpoint
            // is outside them. Rank by first entry, not by distance to that end.
            const auto t = forward / distance2;
            const auto closest = t < 1 ? t : 1.f;
            if (lengthSquared(separation(delta, {v.x*closest, v.y*closest, v.z*closest})) > radius2) continue;
            const auto hit = lengthSquared(separation(delta, {v.x*t, v.y*t, v.z*t}));
            auto entry = t - std::sqrt((hit < radius2 ? radius2-hit : 0.f) / distance2);
#if !ALPHA_PS1
            // Compare times on the original shared horizon, not fractions of
            // differently clipped segments. Never extend the segment itself.
            if (entry > 1.f) continue;
            entry *= view.horizonFraction;
#endif
            if (entry < arrival) arrival = entry;
        }
        if (nearest <= radius2) return {i, nearest, current};
        if (nearest <= region.keepRadius * region.keepRadius && resident(i)) return {i, nearest, retained};
        if (arrival <= 1.f) return {i, arrival, forecast};
        return {i, 0.f, outside};
    }

public:
    void update(std::span<const WorldRegion> regions, unsigned observers, auto observer,
                const RegionRecord* records, unsigned budget, const WorldStreamPolicy& policy, bool moving,
                auto resident, const RegionPreparation* preparation) {
        count_ = 0;
        unsigned prefetchSlots = moving ? policy.prefetchSlots : 0;
#if !ALPHA_PS1
        unsigned allowance = policy.prefetchBytes ? policy.prefetchBytes : budget;
#endif
        auto candidate = [&](unsigned i) {
            return classify(i, regions[i], observers, observer, resident, prefetchSlots ? policy.maxDistance : 0.f);
        };
        for (unsigned i = 0; i < regions.size(); ++i) {
            const auto item = candidate(i);
            if (item.priority == outside) continue;
            unsigned pos = count_;
            while (pos && item.before(near_[pos - 1])) {
                if (pos < N) near_[pos] = near_[pos - 1];
                --pos;
            }
            if (pos < N) near_[pos] = item;
            if (count_ < N) ++count_;
        }
        unsigned accepted[N];
        auto fits = [&](Candidate item) {
#if !ALPHA_PS1
            if (item.priority == forecast && records[item.index].allocation() > allowance) return false;
#endif
            return (item.priority != forecast || prefetchSlots) && records[item.index].allocation() <= budget &&
                (!preparation || preparation->fits(preparation->context, item.index, {accepted, count_}));
        };
        auto accept = [&](Candidate item) {
            if (item.priority == forecast) {
                --prefetchSlots;
#if !ALPHA_PS1
                allowance -= records[item.index].allocation();
#endif
            } else ++required_;
            budget -= records[item.index].allocation();
            accepted[count_] = item.index;
            near_[count_++] = item;
        };
        const auto found = count_;
#if !ALPHA_PS1
        // If the sorted prefix already reached forecasts, every omitted
        // candidate is speculative too. Don't rescan after spending its cap.
        const bool forecastsOnly = found == N && near_[N - 1].priority == forecast;
#endif
        count_ = required_ = 0;
        for (unsigned i = 0; i < found; ++i)
            if (fits(near_[i])) accept(near_[i]);

        // Only rescan under memory pressure. A skipped large neighbour must not
        // starve smaller regions which still fit the remaining slot and budget.
        while (found == N && count_ < N && budget) {
#if !ALPHA_PS1
            if (forecastsOnly && (!prefetchSlots || !allowance)) break;
#endif
            Candidate next{~0u, 0, outside};
            for (unsigned i = 0; i < regions.size(); ++i) {
                if (records[i].allocation() > budget || contains(i)) continue;
                const auto item = candidate(i);
                if (item.before(next) && fits(item)) next = item;
            }
            if (next.priority == outside) break;
            accept(next);
        }
        if (preparation && preparation->selected)
            preparation->selected(preparation->context, {accepted, count_});
    }
    unsigned count() const { return count_; }
    unsigned required() const { return required_; }
    unsigned operator[](unsigned i) const { return near_[i].index; }
    bool contains(unsigned id, bool requiredOnly = false) const {
        for (unsigned i = 0; i < (requiredOnly ? required_ : count_); ++i)
            if (near_[i].index == id) return true;
        return false;
    }
    void skipForecast(unsigned id) {
        for (unsigned i = required_; i < count_; ++i)
            if (near_[i].index == id) {
                for (--count_; i < count_; ++i) near_[i] = near_[i+1];
                break;
            }
    }
};
}

// Reads share the resident slots and byte budget. The default keeps a single
// reader, including on the PlayStation where the CD channel is exclusive.
template<unsigned Slots, class Reader = detail::WorldReader, unsigned Reads = 1>
class WorldStream {
    static_assert(Slots > 0);
    static_assert(Reads > 0 && Reads <= Slots);
#if ALPHA_PS1
    static_assert(Reads == 1);
#endif
    static constexpr unsigned empty = ~0u;
    using Record = detail::RegionRecord;
    struct Slot {
        detail::RegionBuffer buffer;
        unsigned index{empty};
        bool prepared{};
    } slots_[Slots];
    Reader readers_[Reads];
    detail::RegionBuffer index_;
    std::span<const WorldRegion> regions_;
    detail::RegionSelection<Slots> selected_;
    RegionHooks hooks_{};
    const RegionPreparation* preparation_{};
    StreamUsage usage_{};
    WorldStreamPolicy policy_{};
    Vec3 last_{};
    unsigned observers_{};
    Slot* pending_[Reads]{};
    bool dirty_{true}, busy_{}, preparing_[Reads]{}, cancelling_[Reads]{}, moving_{};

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
        slot.prepared = false;
    }
    void leave(Slot& slot) {
        if (slot.prepared) {
            --usage_.prepared;
            ++usage_.discarded;
        } else {
            if (hooks_.leave) hooks_.leave(hooks_.context, slot.index);
            --usage_.resident;
            ++usage_.evicted;
        }
        if (preparation_) preparation_->rollback(preparation_->context, slot.index);
        release(slot);
    }
    Slot* find(unsigned id) {
        for (auto& slot : slots_) if (slot.index == id) return &slot;
        return nullptr;
    }
    bool admitted(unsigned id) const { return selected_.contains(id, true); }
    bool inFlight(const Slot& slot) const {
        for (auto* item : pending_) if (item == &slot) return true;
        return false;
    }
    bool stale(const Slot& slot) const {
        return slot.index != empty && !inFlight(slot) &&
               !selected_.contains(slot.index, !slot.prepared);
    }
    Status activate(Slot& slot) {
        const auto id = slot.index;
        const bool hit = slot.prepared;
        if (hit) {
            --usage_.prepared;
            slot.prepared = false;
        }
        if (hooks_.enter) {
            auto status = hooks_.enter(hooks_.context, id, {slot.buffer.data, records()[id].bytes});
            if (!status) {
                if (preparation_) preparation_->rollback(preparation_->context, id);
                release(slot);
                return status;
            }
        }
        if (hit) ++usage_.hits;
        ++usage_.resident;
        ++usage_.loaded;
        return {};
    }
    Status skipForecast(unsigned id) {
        // A damaged speculative chunk cannot stop a playable region. A direct
        // demand always retries and reports the real error if it persists.
        selected_.skipForecast(id);
        ++usage_.prefetchErrors;
        usage_.pending = activeReads() || usage_.resident + usage_.prepared < selected_.count();
        return {};
    }
    Status failed(Slot& slot, const auto& error) {
        const auto id = slot.index;
        release(slot);
        if (admitted(id)) return fail(error);
        return skipForecast(id);
    }
    Status complete(unsigned channel) {
        auto& slot = *pending_[channel];
        auto& reader = readers_[channel];
        auto& cancelling = cancelling_[channel];
        auto& preparing = preparing_[channel];
        const auto& file = records()[slot.index];
        auto poll = [&] {
            if constexpr (requires { reader.poll(file, slot.buffer.data, cancelling); })
                return reader.poll(file, slot.buffer.data, cancelling);
            else return reader.poll(file, slot.buffer.data);
        };
        auto result = preparing ? Result<bool>{true} : poll();
        if (result && !*result) return {};
        if (!result) reader.finish();
        if (result && preparation_ && (preparing || !cancelling)) {
            preparing = true;
            result = preparation_->prepare(preparation_->context, slot.index, cancelling);
            if (result && !*result) return {};
            if (!result || cancelling) preparation_->rollback(preparation_->context, slot.index);
            preparing = false;
        }
        ++usage_.transitions;
        pending_[channel] = nullptr;
        if (cancelling) {
            release(slot);
            cancelling = false;
            ++usage_.cancelled;
            return {};
        }
        if (!result) return failed(slot, result.error());
        if (admitted(slot.index)) return activate(slot);
        slot.prepared = true;
        ++usage_.prepared;
        return {};
    }
    Status begin(auto& runtime, unsigned id, unsigned channel) {
        auto* slot = find(empty);
        if (!slot) return fail("No free world slot");
        const auto& record = records()[id];
        slot->index = id;
        const unsigned bytes = record.allocation();
        if (bytes > usage_.available() || !slot->buffer.allocate(bytes)) {
            slot->index = empty;
            if (admitted(id)) return fail("Region allocation failed");
            return skipForecast(id);
        }
        addBytes(bytes);
        auto status = readers_[channel].begin(runtime, regions_[id].path, record, slot->buffer.data);
        if (!status) return failed(*slot, status.error());
        pending_[channel] = slot;
        usage_.pending = true;
        return {};
    }
    // Read jobs may finish out of order. Only one preparation callback may
    // spend the shared asset budget in a tick. Cancelled I/O can still drain.
    Status collectReads(auto exhausted, bool& polled) requires (Reads > 1) {
        bool stageUsed{};
        for (unsigned i = 0; i < Reads; ++i) {
            if (!pending_[i] || (!preparing_[i] && !cancelling_[i])) continue;
            if (exhausted()) return {};
            polled = true;
            stageUsed |= preparing_[i];
            if (auto s = complete(i); !s) return s;
        }
        for (unsigned k = 0; !stageUsed && k < selected_.count(); ++k) {
            // Speculation may overlap I/O, but must not take the asset
            // channel away from a foreground read that is still in flight.
            if (preparation_ && k >= selected_.required() && usage_.resident < selected_.required()) break;
            for (unsigned i = 0; i < Reads; ++i) {
                if (!pending_[i] || cancelling_[i] || pending_[i]->index != selected_[k]) continue;
                if (exhausted()) return {};
                polled = true;
                if (auto s = complete(i); !s) return s;
                if (preparation_ && (!pending_[i] || preparing_[i])) stageUsed = true;
                break;
            }
        }
        return {};
    }
    Status pump(auto& runtime, detail::StepDeadline deadline) {
        usage_.transitions = 0;
        usage_.pending = true;
        bool polled{};
        auto timedOut = [&] { return deadline.expired(usage_.transitions + unsigned(polled)); };
        auto exhausted = [&] {
            return usage_.transitions == policy_.transitionsPerFrame || timedOut();
        };
        for (unsigned i = 0; i < Reads; ++i) {
            if (!pending_[i] || admitted(pending_[i]->index)) continue;
            // Cancellation is sticky, including during a direction reversal
            // while a dependency loader is still draining its previous job.
            if (!selected_.contains(pending_[i]->index)) cancelling_[i] = true;
            for (unsigned k = 0; k < selected_.required() && !cancelling_[i]; ++k) {
                auto* foreground = find(selected_[k]);
                if (!foreground) cancelling_[i] = true;
                // The new foreground may already own a read slot while
                // another read still holds the single preparation callback.
                else if constexpr (Reads > 1)
                    if (preparing_[i] && inFlight(*foreground)) cancelling_[i] = true;
            }
        }
        for (auto& slot : slots_) {
            if (!stale(slot)) continue;
            if (exhausted()) return {};
            if (!slot.prepared && hooks_.retire)
                if (auto s = hooks_.retire(hooks_.context, slot.index); !s) return s;
            leave(slot);
            ++usage_.transitions;
        }
        // An already prepared foreground region should not wait behind another
        // transfer (including a cancelled one). Its dependencies are all held.
        if (usage_.prepared && usage_.resident < selected_.required()) {
            for (unsigned i = 0; i < selected_.required(); ++i) {
                auto* slot = find(selected_[i]);
                if (!slot || !slot->prepared) continue;
                if (exhausted()) return {};
                ++usage_.transitions;
                if (auto s = activate(*slot); !s) return s;
            }
        }
        if constexpr (Reads == 1) {
            if (pending_[0]) {
                if (exhausted()) return {};
                if (auto s = complete(0); !s || pending_[0]) return s;
            }
        } else if (auto s = collectReads(exhausted, polled); !s) return s;
        usage_.pending = activeReads() || usage_.resident + usage_.prepared < selected_.count();
        if (!usage_.pending || timedOut()) return {};
        unsigned channel = 0;
        for (unsigned i = 0; i < selected_.count();) {
            const auto id = selected_[i];
            if (find(id)) { ++i; continue; }
            if constexpr (Reads > 1) {
                while (channel < Reads && pending_[channel]) ++channel;
                // A cancelled job owns its buffer until its last write has finished.
                if (channel == Reads || !find(empty) || records()[id].allocation() > usage_.available()) break;
            }
            if constexpr (requires { readers_[0].available(); })
                if (!readers_[channel].available()) break;
            if constexpr (Reads == 1) return begin(runtime, id, 0);
            else {
                if (auto status = begin(runtime, id, channel); !status) return status;
                if (pending_[channel]) { ++i; ++channel; }
                if (deadline.expired(usage_.transitions + 1)) break;
            }
        }
        return {};
    }
    Status step(auto& runtime, unsigned count, auto observer, bool changed) {
        if (busy_ || !index_.data) return fail("World stream unavailable");
        if (!count) return fail("World stream needs an observer");
        const detail::StepDeadline deadline(policy_.microsecondsPerFrame);
        float travel2 = 0;
        for (unsigned i = 0; i < count; ++i) {
            auto view = observer(i);
            if (!detail::validRegionPoint(view.position) || !detail::validRegionPoint(view.travel))
                return fail("Invalid streaming position or motion");
#if !ALPHA_PS1
            if (!(view.horizonFraction > 0 && view.horizonFraction <= 1))
                return fail("Invalid streaming prediction interval");
#endif
            const auto d = detail::lengthSquared(view.travel);
            if (d > travel2) travel2 = d;
        }
        const bool moving = travel2 > 0;
        if (travel2 > policy_.maxDistance * policy_.maxDistance * 1.00001f)
            return fail("Motion exceeds streaming prediction distance");
        UpdateGuard guard(busy_);
        const auto eye = observer(0).position;
        if (dirty_ || observers_ != count || (changed && (count > 1 || moving)) || moving != moving_ ||
            last_.x != eye.x || last_.y != eye.y || last_.z != eye.z) {
            selected_.update(regions_, count, observer, records(), usage_.budget - indexBytes(), policy_, moving,
                             [&](unsigned id) { return !view(id).empty(); },
                             preparation_);
            last_ = eye;
            observers_ = count;
            moving_ = moving;
            dirty_ = false;
        } else if (!usage_.pending) {
            usage_.transitions = 0;
            if (preparation_ && preparation_->tick) preparation_->tick(preparation_->context, false);
            return {};
        }
        auto status = pump(runtime, deadline);
        if (preparation_ && preparation_->tick)
            preparation_->tick(preparation_->context, usage_.pending || usage_.transitions || !status);
        if (!status) {
            usage_.pending = activeReads() != 0;
            dirty_ = true;
        }
        return status;
    }

public:
    static constexpr unsigned capacity = Slots, readLimit = Reads;
    unsigned activeReads() const {
        unsigned count{};
        for (auto* request : pending_) count += request != nullptr;
        return count;
    }
    WorldStream() = default;
    WorldStream(const WorldStream&) = delete;
    WorldStream& operator=(const WorldStream&) = delete;
    ~WorldStream() { close(); }
    StreamUsage usage() const {
        auto snapshot = usage_;
#if !ALPHA_PS1
        if (!dirty_ && index_.data) {
            snapshot.forecastRegions = selected_.count() - selected_.required();
            for (unsigned i = selected_.required(); i < selected_.count(); ++i)
                snapshot.forecastBytes += records()[selected_[i]].allocation();
        }
#endif
        return snapshot;
    }
    // A change in mobile dependencies can alter which neighbours fit even
    // when the observer stands still. Keep all completed reads and slots.
    void refresh() { dirty_ = true; }

    // The manifest, paths and hook context must outlive this session. No file payloads
    // are allocated until update requests them.
    [[nodiscard]] Status open(auto& runtime, std::span<const WorldRegion> regions, RegionHooks hooks = {},
                              unsigned budget = GameLimits::streamBytes,
                              const RegionPreparation* preparation = nullptr, WorldStreamPolicy policy = {}) {
        if (busy_ || index_.data) return fail("World stream already open");
        if (preparation && (!preparation->fits || !preparation->prepare || !preparation->rollback))
            return fail("Incomplete streaming preparation hooks");
        if (!budget || budget > GameLimits::streamBytes || regions.empty() || regions.size() > budget / sizeof(Record))
            return fail("Invalid world stream budget or region count");
        if (!(policy.lookAheadSeconds >= 0 && policy.lookAheadSeconds <= 60 && policy.maxDistance >= 0 &&
              policy.maxDistance <= 1.e18f && policy.teleportDistance >= 0 && policy.teleportDistance <= 1.e18f) ||
            !policy.transitionsPerFrame)
            return fail("Invalid world streaming policy");
        float smallest = 5.e17f;
        for (const auto& entry : regions) {
            if (!detail::validRegion(entry)) return fail("Invalid region path, center or radii");
            if (entry.loadRadius < smallest) smallest = entry.loadRadius;
        }
        if (!policy.maxDistance) policy.maxDistance = 2 * smallest;
        if (!policy.teleportDistance) policy.teleportDistance = policy.maxDistance;
        if (!policy.lookAheadSeconds) policy.prefetchSlots = 0;
        const unsigned bytes = unsigned(regions.size() * sizeof(Record));
        detail::RegionBuffer table;
        if (!table.allocate(bytes)) return fail("Cannot allocate region index");
        auto* files = reinterpret_cast<Record*>(table.data);
        for (unsigned i = 0; i < regions.size(); ++i) ::new (files + i) Record{};
        if (auto status = readers_[0].index(runtime, regions, files); !status) return status;
        for (unsigned i = 1; i < Reads; ++i) {
            if constexpr (requires { readers_[i].shareIndex(readers_[0]); })
                readers_[i].shareIndex(readers_[0]);
            else if (auto status = readers_[i].index(runtime, regions, files); !status) return status;
        }
        for (unsigned i = 0; i < regions.size(); ++i)
            if (!files[i].bytes || files[i].allocation() > budget - bytes)
                return fail("Empty region or region exceeds stream budget");
        index_.data = table.data;
        table.data = nullptr;
        regions_ = regions;
        hooks_ = hooks;
        preparation_ = preparation;
        policy_ = policy;
        usage_ = {.budget = budget};
        addBytes(bytes);
        dirty_ = true;
        moving_ = false;
        return {};
    }

    [[nodiscard]] WorldObserver predict(Vec3 eye, Vec3 velocity) const {
        if (!policy_.prefetchSlots) return {eye};
        if (!detail::validRegionPoint(velocity)) return {eye, velocity};
        auto scale = policy_.lookAheadSeconds;
        const auto speed2 = detail::lengthSquared(velocity);
        const auto limit = policy_.maxDistance;
        if (speed2 * scale * scale > limit * limit) {
            scale = limit / std::sqrt(speed2);
#if !ALPHA_PS1
            const auto fraction = scale / policy_.lookAheadSeconds;
            if (!(fraction > 0)) return {eye};
            return {eye, {velocity.x*scale, velocity.y*scale, velocity.z*scale}, fraction < 1 ? fraction : 1.f};
#endif
        }
        return {eye, {velocity.x*scale, velocity.y*scale, velocity.z*scale}};
    }
    // dt is the elapsed simulation time between two samples of the SAME actor.
    // Pauses and warps reset prediction without postponing the real position.
    [[nodiscard]] WorldObserver track(Vec3 eye, Vec3 previous, float dt) const {
        if (!policy_.prefetchSlots || !(dt >= 1.e-6f && dt <= policy_.lookAheadSeconds)) return {eye};
        auto delta = detail::separation(eye, previous);
        const auto d = detail::lengthSquared(delta);
        if (!(d > 0 && d <= policy_.teleportDistance * policy_.teleportDistance)) return {eye};
        const auto scale = 1.f / dt;
        return predict(eye, {delta.x * scale, delta.y * scale, delta.z * scale});
    }
    [[nodiscard]] Status update(auto& runtime, Vec3 eye) {
        return updateViews(runtime, {&eye, 1});
    }
    [[nodiscard]] Status update(auto& runtime, Vec3 eye, Vec3 velocity) {
        const auto view = predict(eye, velocity);
        return updateObservers(runtime, {&view, 1});
    }
    [[nodiscard]] Status updateViews(auto& runtime, std::span<const Vec3> eyes, bool changed = true) {
        return step(runtime, unsigned(eyes.size()), [&](unsigned i) { return WorldObserver{eyes[i]}; }, changed);
    }
    [[nodiscard]] Status updateObservers(auto& runtime, std::span<const WorldObserver> observers, bool changed = true) {
        return step(runtime, unsigned(observers.size()), [&](unsigned i) -> const WorldObserver& { return observers[i]; }, changed);
    }
    bool prepared(unsigned id) const {
        if (id != empty)
            for (const auto& slot : slots_) if (slot.index == id) return slot.prepared;
        return false;
    }

    bool pending(unsigned id) const {
        for (auto* request : pending_) if (request && request->index == id) return true;
        return false;
    }
    unsigned bytes(unsigned id) const {
        return id < regions_.size() && (pending(id) || prepared(id) || !view(id).empty()) ? records()[id].allocation() : 0;
    }
    std::span<const unsigned char> view(unsigned id) const {
        if (id != empty)
            for (const auto& slot : slots_)
                if (slot.index == id && !inFlight(slot) && !slot.prepared)
                    return {slot.buffer.data, records()[id].bytes};
        return {};
    }
    void each(auto&& visitor) const {
        for (const auto& slot : slots_)
            if (slot.index != empty && !inFlight(slot) && !slot.prepared)
                visitor(slot.index, std::span<const unsigned char>(slot.buffer.data, records()[slot.index].bytes));
    }
private:
    void drain() {
        if (preparation_ && preparation_->selected) preparation_->selected(preparation_->context, {});
        for (unsigned i = 0; i < Reads; ++i) {
            if (!pending_[i]) continue;
            readers_[i].finish();
            if (preparing_[i]) preparation_->rollback(preparation_->context, pending_[i]->index);
            preparing_[i] = cancelling_[i] = false;
            release(*pending_[i]);
            pending_[i] = nullptr;
            usage_.pending = false;
            ++usage_.cancelled;
        }
        for (auto& slot : slots_) if (slot.index != empty) leave(slot);
    }
public:
    // A committed full restore invalidates the loaded ECS set. Keep the
    // verified index, but never retire old handles into the new journal.
    void invalidate() {
        if (!index_.data || busy_) return;
        UpdateGuard guard(busy_);
        drain();
        usage_.pending = false;
        dirty_ = true;
    }
    void close() {
        if (!index_.data || busy_) return;
        UpdateGuard guard(busy_);
        drain();
        index_.clear();
        usage_.used = 0;
        usage_.pending = false;
        hooks_ = {};
        preparation_ = nullptr;
        regions_ = {};
    }
};

}
