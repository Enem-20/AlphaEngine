#pragma once
#include <Alpha/Engine/FixedArchive.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <cstring>
#include <span>
#if !ALPHA_PS1
#include <unordered_set>
#endif

namespace Alpha::Engine {

// Temporary membership lookup during scene staging. Do not create, initialize
// or register physics for authored objects until their region is admitted.
class WorldMembership {
#if ALPHA_PS1
    std::span<const unsigned> ids_;
#else
    std::unordered_set<unsigned> ids_;
#endif
  public:
    explicit WorldMembership(std::span<const unsigned> ids) : ids_(ids.begin(), ids.end()) {}
    bool empty() const { return ids_.empty(); }
    bool contains(unsigned id) const {
#if ALPHA_PS1
        for (auto i : ids_)
            if (id == i) return true;
        return false;
#else
        return ids_.contains(id);
#endif
    }
};

struct WorldObjectUsage {
    unsigned bytes{}, peak{}, saved{}, budget{};
};

namespace detail {
// One canonical baseline per loaded region. An unchanged region drops the
// baseline on departure. Modified regions retain the last complete record,
// including deleted objects and component membership, until they return.
class WorldObjects {
    struct Entry {
        Entry* next;
        unsigned region, size;
        bool modified, resident;
        unsigned char* data() { return reinterpret_cast<unsigned char*>(this + 1); }
        unsigned allocation() const { return sizeof(Entry) + size; }
    };
    Entry* records_{};
    WorldObjectUsage usage_{};
    Entry** find(unsigned region) {
        auto** link = &records_;
        while (*link && (*link)->region != region)
            link = &(*link)->next;
        return link;
    }
    void drop(Entry* record) {
        usage_.bytes -= record->allocation();
        if (!record->resident) usage_.saved -= record->allocation();
        sceneArena().release(record);
    }
    static Status capture(FixedWriter& out, auto& runtime, auto& scenes, auto slots) {
        for (auto i : slots) {
            auto* object = scenes.object(runtime, i);
            if (!out.write(bool(object))) return fail("Cannot store world object");
            if (object)
                if (auto s = object->captureRegion(out); !s) return s;
        }
        return {};
    }
    Result<Entry*> snapshot(unsigned region, auto& runtime, auto& scenes, auto slots) {
        auto measure = FixedWriter::measure(region);
        if (auto s = capture(measure, runtime, scenes, slots); !s) return fail(s.error());
        auto size = measure.finish();
        if (!size || *size > usage_.budget - usage_.bytes || sizeof(Entry) > usage_.budget - usage_.bytes - *size)
            return fail("World object state budget exceeded");
        auto* memory = sceneArena().allocate(sizeof(Entry) + *size);
        if (!memory) return fail("World object state allocation failed");
        auto* entry = ::new (memory) Entry{nullptr, region, *size, false, true};
        usage_.bytes += entry->allocation();
        if (usage_.bytes > usage_.peak) usage_.peak = usage_.bytes;
        FixedWriter out(entry->data(), *size, region);
        auto captured = capture(out, runtime, scenes, slots);
        if (!captured || !out.finish()) {
            drop(entry);
            return fail("World object changed while capturing state");
        }
        return entry;
    }
    static Status destroy(auto& runtime, auto& scenes, auto slots) {
        for (auto slot : slots)
            if (auto s = scenes.releaseWorld(runtime, slot); !s) return s;
        return {};
    }
    Status spawn(unsigned id, auto& runtime, auto& scenes, auto slots) {
        auto* entry = *find(id);
        FixedReader in(entry ? entry->data() : nullptr, entry ? entry->size : 0, id);
        if (entry && !in.valid()) return fail("Invalid world object snapshot");
        for (auto slot : slots) {
            bool exists = true;
            if (entry && !in.read(exists)) return fail("Incomplete world object snapshot");
            if (!exists) continue;
            if (auto s = scenes.spawnWorld(runtime, slot, !entry); !s) return s;
            if (entry) {
                auto* object = scenes.object(runtime, slot);
                if (!object) return fail("Missing world spawn");
                if (auto s = object->restoreRegion(in); !s) return s;
                scenes.restoredWorld(runtime, slot);
            }
        }
        if (entry) {
            if (auto s = in.finish(); !s) return s;
            usage_.saved -= entry->allocation();
            entry->resident = true;
        } else {
            auto baseline = snapshot(id, runtime, scenes, slots);
            if (!baseline) return fail(baseline.error());
            (*baseline)->next = records_;
            records_ = *baseline;
        }
        return {};
    }

  public:
    WorldObjects() = default;
    WorldObjects(const WorldObjects&) = delete;
    WorldObjects& operator=(const WorldObjects&) = delete;
    ~WorldObjects() { clear(); }
    void clear(unsigned budget = 0) {
        while (records_) {
            auto* entry = records_;
            records_ = records_->next;
            drop(entry);
        }
        usage_ = {.budget = budget};
    }
    Status enter(unsigned id, auto& runtime, auto& scenes, auto slots) {
        if (slots.empty()) return {};
        if (auto* record = *find(id); record && record->resident) return fail("Duplicate world admission");
        auto s = spawn(id, runtime, scenes, slots);
        if (!s) (void)destroy(runtime, scenes, slots);
        return s;
    }
    Status retire(unsigned id, auto& runtime, auto& scenes, auto slots) {
        if (slots.empty()) return {};
        auto** link = find(id);
        auto* old = *link;
        if (!old || !old->resident) return fail("Unknown world region");
        auto saved = snapshot(id, runtime, scenes, slots);
        if (!saved) return fail(saved.error());
        auto* current = *saved;
        const bool changed = old->modified || old->size != current->size ||
                             std::memcmp(old->data(), current->data(), current->size) != 0;
        if (auto s = destroy(runtime, scenes, slots); !s) {
            drop(current);
            return s;
        }
        *link = old->next;
        drop(old);
        if (changed) {
            current->next = *link;
            current->resident = false;
            current->modified = true;
            usage_.saved += current->allocation();
            *link = current;
        } else
            drop(current);
        return {};
    }
    unsigned bytes(unsigned id) const {
        for (auto* it = records_; it; it = it->next)
            if (it->region == id) return it->allocation();
        return 0;
    }
    WorldObjectUsage usage() const { return usage_; }
};
} // namespace detail
} // namespace Alpha::Engine
