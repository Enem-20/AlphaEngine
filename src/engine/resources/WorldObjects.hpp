#pragma once
#include <Alpha/Engine/FixedArchive.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Engine/detail/WorldDelta.hpp>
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
// The resident baseline is a packed sequence of length-prefixed default
// objects. A dormant region owns only edits, keyed by its authored ordinals.
// Temporary storage is reused across objects and charged to the same budget.
class WorldObjects {
    using Byte = unsigned char;
    using Bytes = std::span<const Byte>;
    struct Entry {
        Entry* next;
        unsigned region, size;
        Byte* data() { return reinterpret_cast<Byte*>(this + 1); }
        unsigned allocation() const { return sizeof(Entry) + size; }
    };
    Entry *live_{}, *saved_{};
    WorldObjectUsage usage_{};
    unsigned shared_{};
    static Entry** find(Entry*& records, unsigned region) {
        auto** link = &records;
        while (*link && (*link)->region != region) link = &(*link)->next;
        return link;
    }
    void drop(Entry* record) {
        if (!record) return;
        usage_.bytes -= record->allocation();
        sceneArena().release(record);
    }
    Entry* allocate(unsigned id, unsigned size) {
        const auto room = usage_.budget - usage_.bytes;
        if (size > room || sizeof(Entry) > room - size) return nullptr;
        auto* memory = sceneArena().allocate(sizeof(Entry) + size);
        if (!memory) return nullptr;
        auto* entry = ::new (memory) Entry{nullptr, id, size};
        usage_.bytes += entry->allocation();
        if (usage_.bytes + shared_ > usage_.peak) usage_.peak = usage_.bytes + shared_;
        return entry;
    }
    struct Scratch {
        WorldObjects& pool;
        Entry* entry{};
        ~Scratch() { pool.drop(entry); }
        Byte* reserve(unsigned size) {
            if (!entry || entry->size < size) {
                pool.drop(entry);
                entry = pool.allocate(0, size);
            }
            return entry ? entry->data() : nullptr;
        }
    };
    static Status capture(FixedWriter& out, Entry* buffer, auto& runtime, auto& scenes, auto slots, auto skip) {
        for (auto i : slots) {
            if (!out.tryWrite(Byte{})) return fail("World baseline overflow");
            const auto before = out.remaining();
            if (!skip(i)) {
                auto* object = scenes.object(runtime, i);
                if (!object) return fail("Missing world spawn");
                if (auto s = object->captureRegion(out); !s) return s;
            }
            const unsigned size = before - out.remaining();
            // A small object costs one byte of framing. Extend the header
            // only when the actual payload does not fit in that byte.
            if (size >= 255 && !out.tryWrite(0u)) return fail("World baseline overflow");
            if (buffer) {
                auto* header = buffer->data() + buffer->size - before - 1;
                if (size < 255) *header = Byte(size);
                else {
                    *header = 255;
                    std::memmove(header + 5, header + 1, size);
                    fixed_detail::write(header + 1, size);
                }
            }
        }
        return {};
    }
    Result<Entry*> baseline(unsigned region, auto& runtime, auto& scenes, auto slots, auto skip) {
        auto fill = [&](Entry* entry) -> Result<Entry*> {
            FixedWriter out(entry->data(), entry->size, region);
            auto s = capture(out, entry, runtime, scenes, slots, skip);
            if (out.valid() && s && !out.remaining()) return entry;
            drop(entry);
            if (!s && out.valid()) return fail(s.error());
            return nullptr;
        };
        // Uniform batches only need to measure one record. A size mismatch
        // falls back to the exact heterogeneous layout without publishing it.
        auto measure = FixedWriter::measure(region);
        const auto batch = std::span(slots.data(), slots.size());
        const auto start = measure.remaining();
        if (auto s = capture(measure, nullptr, runtime, scenes, batch.first(1), skip); !s) return fail(s.error());
        const auto stride = start - measure.remaining();
        // Never extrapolate a skipped slot or an extended-length record.
        if (stride > 1 && stride <= 255 && batch.size() <= start / stride) {
            const auto predicted = FixedWriter::headerSize + stride * unsigned(batch.size());
            if (auto* entry = allocate(region, predicted)) {
                auto result = fill(entry);
                if (!result || *result) return result;
            }
        }
        if (auto s = capture(measure, nullptr, runtime, scenes, batch.subspan(1), skip); !s) return fail(s.error());
        auto size = measure.finish();
        auto* entry = size ? allocate(region, *size) : nullptr;
        if (!entry) return fail("World object state budget exceeded");
        auto result = fill(entry);
        if (result && !*result) return fail("World object changed while capturing baseline");
        return result;
    }
    static Bytes next(const Byte*& cursor) {
        unsigned count = *cursor++;
        if (count == 255) {
            count = fixed_detail::read<unsigned>(cursor);
            cursor += 4;
        }
        const Byte* data = cursor;
        cursor = data + count;
        return {data, count};
    }

    // Most objects fit exactly in the original size. Only measure again if
    // adding a component or growing a variable-length field needs more room.
    static Result<Bytes> current(Scratch& scratch, auto& obj, unsigned expected) {
        for (bool retry = false;; retry = true) {
            auto* buffer = scratch.reserve(expected + FixedWriter::headerSize);
            if (!buffer) return fail("World object state budget exceeded");
            FixedWriter out(buffer, scratch.entry->size, 0);
            auto result = obj.captureRegion(out);
            if (result)
                return Bytes{buffer + FixedWriter::headerSize,
                             scratch.entry->size - out.remaining() - FixedWriter::headerSize};
            if (retry) return fail(result.error());
            auto measure = FixedWriter::measure(0);
            if (auto s = obj.captureRegion(measure); !s) return fail(s.error());
            auto size = measure.finish();
            if (!size || *size <= expected + FixedWriter::headerSize) return fail(result.error());
            expected = *size - FixedWriter::headerSize;
        }
    }

    static unsigned fingerprint(Bytes original) {
        auto hash = fixed_detail::mix(2166136261u, unsigned(original.size()));
        // Keep the hash order stable while allowing independent loads
        // to overlap the multiply latency on in-order processors.
        while (original.size() >= 16) {
            const auto* p = original.data();
            hash = fixed_detail::mix(hash, fixed_detail::read<unsigned>(p));
            hash = fixed_detail::mix(hash, fixed_detail::read<unsigned>(p + 4));
            hash = fixed_detail::mix(hash, fixed_detail::read<unsigned>(p + 8));
            hash = fixed_detail::mix(hash, fixed_detail::read<unsigned>(p + 12));
            original = original.subspan(16);
        }
        while (original.size() >= 4) {
            hash = fixed_detail::mix(hash, fixed_detail::read<unsigned>(original.data()));
            original = original.subspan(4);
        }
        for (auto b : original) hash = fixed_detail::mix(hash, b);
        return hash;
    }
    Result<Entry*> changes(Entry& base, auto& runtime, auto& scenes, auto slots, auto skip, unsigned& restoreScratch) {
        Scratch temp{*this};
        // Preserve the complete edits already staged. If the journal grows
        // past the buffer, only the tail needs a second capture.
        Byte small[1024];
        unsigned prefix{}, restart{};
        const Byte* resume = base.data() + FixedWriter::headerSize;
        auto pass = [&](Byte* dst, unsigned capacity) -> Result<unsigned> {
            const Byte* cursor = resume;
            unsigned used = prefix;
            for (unsigned ordinal = restart; ordinal < slots.size(); ++ordinal) {
                auto slot = slots[ordinal];
                auto* start = cursor;
                auto original = next(cursor);
                if (skip(slot)) continue;
                auto* obj = scenes.object(runtime, slot);
                Bytes value{};
                if (obj) {
                    auto result = current(temp, *obj, unsigned(original.size()));
                    if (!result) return fail(result.error());
                    value = *result;
                    if (value.size() == original.size() && !std::memcmp(original.data(), value.data(), value.size())) continue;
                }
                if (usage_.budget - used < 16) return fail("World delta too large");
                const unsigned room = used < capacity ? capacity - used : 0;
                unsigned length = 0;
                if (obj) {
                    if (value.size() + sizeof(Entry) > restoreScratch)
                        restoreScratch = unsigned(value.size() + sizeof(Entry));
                    length = room >= 16 ? WorldDelta::tryEncode(original, value, {dst + used + 16, room - 16}) : ~0u;
                    if (length == ~0u) length = WorldDelta::size(original, value);
                    if (length > usage_.budget - used - 16) return fail("World delta too large");
                }
                if (room >= 16 + length) {
                    auto* data = dst + used;
                    fixed_detail::write(data, ordinal);
                    fixed_detail::write(data + 4, unsigned(value.size()));
                    fixed_detail::write(data + 8, fingerprint(original));
                    fixed_detail::write(data + 12, length);
                } else if (used <= capacity) {
                    prefix = used;
                    restart = ordinal;
                    resume = start;
                }
                used += 16 + length;
            }
            return used;
        };
        auto size = pass(small, sizeof(small));
        if (!size) return fail(size.error());
        if (!*size) return nullptr;
        auto* result = allocate(base.region, *size);
        if (!result) return fail("World object state budget exceeded");
        if (*size <= sizeof(small)) prefix = *size;
        std::memcpy(result->data(), small, prefix);
        if (prefix == *size) return result;
        auto written = pass(result->data(), result->size);
        if (!written || *written != result->size) {
            drop(result);
            return fail("World objects changed during capture");
        }
        return result;
    }

    static Status eachEdit(Bytes data, unsigned count, unsigned limit, auto visit) {
        unsigned first{};
        while (!data.empty()) {
            if (data.size() < 16) return fail("Truncated world delta");
            const auto index = fixed_detail::read<unsigned>(data.data());
            const auto size = fixed_detail::read<unsigned>(data.data() + 4);
            const auto hash = fixed_detail::read<unsigned>(data.data() + 8);
            const auto length = fixed_detail::read<unsigned>(data.data() + 12);
            data = data.subspan(16);
            if (index < first || index >= count || size > limit || length > data.size() || bool(size) != bool(length))
                return fail("Invalid world delta");
            if (auto s = visit(index, size, hash, data.first(length)); !s) return s;
            data = data.subspan(length);
            first = index + 1;
        }
        return {};
    }
    Status apply(Entry& base, Entry& edits, auto& runtime, auto& scenes, auto slots) {
        Scratch temp{*this};
        const Byte* cursor = base.data() + FixedWriter::headerSize;
        unsigned i{};
        return eachEdit({edits.data(), edits.size}, unsigned(slots.size()), usage_.budget,
            [&](unsigned index, unsigned size, unsigned hash, Bytes patch) -> Status {
                while (i < index) { (void)next(cursor); ++i; }
                const auto original = next(cursor);
                ++i;
                if (original.empty() || fingerprint(original) != hash)
                    return fail("World object defaults changed");
                const unsigned slot = slots[index];
                if (!size) return scenes.releaseWorld(runtime, slot);
                auto* data = temp.reserve(size);
                if (!data) return fail("World restore budget exceeded");
                if (auto s = WorldDelta::applyToScratch(original, patch, {data, size}); !s) return s;
                auto in = FixedReader::nested(data, size, usage_.budget);
                auto* obj = scenes.object(runtime, slot);
                if (!obj) return fail("Missing world spawn");
                // The default instance is still private to this admission.
                // Keep its slot and handle instead of spawning it a second time.
                if constexpr (requires { obj->discardRegionDefaults(); })
                    obj->discardRegionDefaults();
                else {
                    if (auto s = scenes.releaseWorld(runtime, slot); !s) return s;
                    if (auto s = scenes.spawnWorld(runtime, slot, false); !s) return s;
                    obj = scenes.object(runtime, slot);
                    if (!obj) return fail("Missing world spawn");
                }
                if (auto s = obj->restoreRegion(in); !s) return s;
                if (auto s = in.finish(); !s) return s;
                scenes.restoredWorld(runtime, slot);
                return {};
            });
    }
    static Status destroy(auto& runtime, auto& scenes, auto slots, auto skip) {
        for (auto slot : slots)
            if (!skip(slot))
                if (auto s = scenes.releaseWorld(runtime, slot); !s) return s;
        return {};
    }
    void save(Entry* entry) {
        if (!entry) return;
        entry->next = saved_;
        saved_ = entry;
        usage_.saved += entry->allocation();
    }
    static constexpr auto all = [](unsigned) { return false; };

  public:
    WorldObjects() = default;
    WorldObjects(const WorldObjects&) = delete;
    WorldObjects& operator=(const WorldObjects&) = delete;
    ~WorldObjects() { clear(); }
    void clear(unsigned budget = 0) {
        for (Entry* list : {live_, saved_})
            while (list) {
                auto* it = list;
                list = it->next;
                drop(it);
            }
        live_ = saved_ = nullptr;
        shared_ = 0;
        usage_ = {.budget = budget};
    }
    void swap(WorldObjects& other) {
        std::swap(live_, other.live_);
        std::swap(saved_, other.saved_);
        std::swap(usage_, other.usage_);
        std::swap(shared_, other.shared_);
    }
    void limit(unsigned budget, unsigned shared) {
        shared_ = shared;
        usage_.budget = budget - shared;
    }
    template<class Skip = decltype(all)>
    Status enter(unsigned id, auto& runtime, auto& scenes, auto slots, Skip skip = all) {
        if (slots.empty()) return {};
        if (*find(live_, id)) return fail("Duplicate world admission");
        auto spawn = [&]() -> Status {
            for (auto slot : slots)
                if (!skip(slot))
                    if (auto s = scenes.spawnWorld(runtime, slot, true); !s) return s;
            auto record = baseline(id, runtime, scenes, slots, skip);
            if (!record) return fail(record.error());
            auto* entry = *record;
            auto** link = find(saved_, id);
            if (auto* saved = *link) {
                if (auto s = apply(*entry, *saved, runtime, scenes, slots); !s) {
                    drop(entry);
                    return s;
                }
                *link = saved->next;
                usage_.saved -= saved->allocation();
                drop(saved);
            }
            entry->next = live_;
            live_ = entry;
            return {};
        };
        auto s = spawn();
        if (!s) (void)destroy(runtime, scenes, slots, skip);
        return s;
    }
    template<class Skip = decltype(all)>
    Status retire(unsigned id, auto& runtime, auto& scenes, auto slots, Skip skip = all) {
        if (slots.empty()) return {};
        auto** link = find(live_, id);
        auto* old = *link;
        if (!old) return fail("Unknown world region");
        unsigned scratch{};
        auto record = changes(*old, runtime, scenes, slots, skip, scratch);
        if (!record) return fail(record.error());
        if (auto s = destroy(runtime, scenes, slots, skip); !s) {
            drop(*record);
            return s;
        }
        *link = old->next;
        drop(old);
        save(*record);
        return {};
    }
    // Export is non-destructive, including when a later save stage fails.
    Result<unsigned> write(FixedWriter& out, auto& runtime, auto& scenes, auto region, auto skip) {
        auto emit = [&](Entry* e) -> Status {
            if (e && (!out.tryWrite(e->region, e->size) || !out.writeBytes(e->data(), e->size)))
                return fail("Cannot write world journal");
            return {};
        };
        for (auto* e = saved_; e; e = e->next)
            if (auto s = emit(e); !s) return fail(s.error());
        // A restore stages all patches together before re-admitting the
        // previously resident regions, even though export emits one at a time.
        unsigned required = usage_.bytes, scratch{};
        for (auto* e = live_; e; e = e->next) {
            auto patch = changes(*e, runtime, scenes, region(e->region), skip, scratch);
            if (!patch) return fail(patch.error());
            if (!*patch) continue;
            const unsigned n = (*patch)->allocation();
            auto result = emit(*patch);
            drop(*patch);
            if (!result) return fail(result.error());
            if (n > usage_.budget - required) return fail("World restore budget exceeded");
            required += n;
        }
        if (scratch > usage_.budget - required) return fail("World restore budget exceeded");
        if (auto s = out.write(~0u); !s) return fail(s.error());
        return required + scratch;
    }
    Status read(FixedReader& in, const auto& world) {
        if (live_ || saved_) return fail("World journal already populated");
        for (;;) {
            unsigned id{}, size{};
            if (!in.tryRead(id)) return fail("Truncated world journal");
            if (id == ~0u) return {};
            if (id >= world.regions.size() || *find(saved_, id) || !in.tryRead(size) || !size)
                return fail("Invalid world region record");
            auto data = in.readBytes(size);
            if (!data) return fail(data.error());
            if (auto s = eachEdit({*data, size}, world.offsets[id + 1] - world.offsets[id], usage_.budget,
                                  [](auto...) -> Status { return {}; }); !s) return s;
            auto* record = allocate(id, size);
            if (!record) return fail("World journal exceeds memory budget");
            std::memcpy(record->data(), *data, size);
            save(record);
        }
    }
    unsigned bytes(unsigned id) const {
        for (auto* e : {live_, saved_})
            for (; e; e = e->next)
                if (e->region == id) return e->allocation();
        return 0;
    }
    WorldObjectUsage usage() const { return usage_; }
};
} // namespace detail
} // namespace Alpha::Engine
