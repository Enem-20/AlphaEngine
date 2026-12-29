#pragma once

#include <Alpha/Engine/FixedArchive.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <cstring>
#include <span>
#include <utility>

namespace Alpha::Engine::detail {
// One complete journal per inactive scene, sorted by key for deterministic
// saves and a single-pass uniqueness check on load.
class WorldHistory {
    struct Entry {
        Entry* next;
        unsigned key, size;
        unsigned char* data() { return reinterpret_cast<unsigned char*>(this + 1); }
        unsigned allocation() const { return sizeof(Entry) + size; }
    };
    Entry* records_{};
    unsigned bytes_{};

    Entry** find(unsigned key) {
        auto** link = &records_;
        while (*link && (*link)->key < key) link = &(*link)->next;
        return link;
    }
    static Entry* allocate(unsigned key, unsigned size, unsigned used) {
        if (size > ~0u - used || sizeof(Entry) > ~0u - used - size) return nullptr;
        auto* memory = sceneArena().allocate(sizeof(Entry) + size);
        return memory ? ::new (memory) Entry{nullptr, key, size} : nullptr;
    }
    void remove(Entry*& link) {
        auto* old = link;
        link = old->next;
        bytes_ -= old->allocation();
        sceneArena().release(old);
    }

  public:
    WorldHistory() = default;
    WorldHistory(const WorldHistory&) = delete;
    WorldHistory& operator=(const WorldHistory&) = delete;
    ~WorldHistory() { clear(); }

    unsigned bytes() const { return bytes_; }
    void clear() {
        while (records_) remove(records_);
    }
    void swap(WorldHistory& other) {
        std::swap(records_, other.records_);
        std::swap(bytes_, other.bytes_);
    }
    std::span<const unsigned char> get(unsigned key) const {
        for (auto* e = records_; e && e->key <= key; e = e->next)
            if (e->key == key) return {e->data(), e->size};
        return {};
    }
    void erase(unsigned key) {
        auto& link = *find(key);
        if (link && link->key == key) remove(link);
    }

    Status store(unsigned key, unsigned budget, auto encode, unsigned capacity = ~0u) {
        auto measure = FixedWriter::measure(key);
        if (auto s = encode(measure); !s) return s;
        auto size = measure.finish();
        if (!size || *size > budget) return fail("Scene journal exceeds budget");

        auto& link = *find(key);
        const bool replace = link && link->key == key;
        // The previous copy remains live until encoding succeeds.
        if (bytes_ > capacity || sizeof(Entry) > capacity - bytes_ || *size > capacity - bytes_ - sizeof(Entry))
            return fail("Scene history exceeds worldStateBytes");
        auto* entry = allocate(key, *size, bytes_);
        if (!entry) return fail("Scene journal allocation failed");
        FixedWriter out(entry->data(), *size, key);
        auto s = encode(out);
        if (!s || out.remaining() || !out.finish()) {
            sceneArena().release(entry);
            if (!s) return s;
            return fail("Scene journal changed while saving");
        }
        if (replace) remove(link);
        entry->next = link;
        link = entry;
        bytes_ += entry->allocation();
        return {};
    }

    Status write(FixedWriter& out) const {
        unsigned count{};
        for (auto* e = records_; e; e = e->next) ++count;
        if (auto s = out.write(count); !s) return s;
        for (auto* e = records_; e; e = e->next) {
            if (auto s = out.write(e->key, e->size); !s) return s;
            if (auto s = out.writeBytes(e->data(), e->size); !s) return s;
        }
        return {};
    }
    Status read(FixedReader& in, auto limit, unsigned capacity = ~0u) {
        clear();
        unsigned count{}, previous{};
        if (!in.read(count) || count > in.remaining() / (2 * sizeof(unsigned) + FixedReader::headerSize))
            return fail("Invalid scene journal count");
        auto** tail = &records_;
        for (unsigned i = 0; i < count; ++i) {
            unsigned key{}, size{};
            if (!in.read(key, size) || (i && key <= previous) ||
                size < FixedReader::headerSize || size > limit(key))
                return fail("Invalid scene journal entry");
            auto data = in.readBytes(size);
            if (!data || !FixedReader(*data, size, key).valid()) return fail("Invalid scene journal archive");
            if (sizeof(Entry) > capacity - bytes_ || size > capacity - bytes_ - sizeof(Entry))
                return fail("Saved history exceeds worldStateBytes");
            auto* entry = allocate(key, size, bytes_);
            if (!entry) return fail("Scene journal allocation failed");
            std::memcpy(entry->data(), *data, size);
            bytes_ += entry->allocation();
            *tail = entry;
            tail = &entry->next;
            previous = key;
        }
        return {};
    }
};
}
