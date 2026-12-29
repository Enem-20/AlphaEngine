#pragma once

#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Engine/FixedArchive.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Engine/detail/GameArenas.hpp>
#include <cstdint>
#include <cstring>
#include <utility>

namespace Alpha::Engine::detail {

// A traveller has one stable key and, for authored objects, a permanent slot.
// A live handle and a sleeping snapshot are mutually exclusive. An authored
// entry without either is a deletion and continues to own its original slot.
class WorldTravellers {
    static constexpr unsigned none = ~0u;
#if ALPHA_PS1
    using Handle = unsigned;
#else
    using Handle = std::uint64_t;
#endif
    struct Snapshot {
        unsigned char* data{};
        unsigned size{};
        Snapshot() = default;
        Snapshot(const Snapshot&) = delete;
        Snapshot& operator=(const Snapshot&) = delete;
        ~Snapshot() { clear(); }
        void clear() {
            if (data) sceneArena().release(data);
            data = nullptr;
            size = 0;
        }
        bool allocate(unsigned n) {
            data = static_cast<unsigned char*>(sceneArena().allocate(n));
            if (!data) return false;
            size = n;
            return true;
        }
    };
    struct Entry {
        Entry* next;
        Handle handle;
        unsigned key, slot, region;
        Snapshot state;
        Vec3 position{};
        unsigned bytes() const { return sizeof(Entry) + state.size; }
        bool dynamic() const { return slot == none; }
        unsigned destination(Vec3 point, auto& nearest) const {
            if (point.x == position.x && point.y == position.y && point.z == position.z) return region;
            return nearest(point);
        }

        Status capture(auto& object, Snapshot& target, unsigned available) const {
            auto write = [&](FixedWriter& out) -> Status {
                // Only a runtime spawn needs a name. Authored names come from the level.
                if (dynamic()) {
                    if constexpr (requires { object.name().data(); object.name().size(); }) {
                        const auto& name = object.name();
                        if (name.size() >= none || (!GameLimits::dynamic && name.size() >= GameLimits::objectNameBytes))
                            return fail("Traveller name too long");
                        const auto n = unsigned(name.size());
                        for (unsigned i = 0; i < n; ++i)
                            if (!name.data()[i]) return fail("Invalid traveller name");
                        if (!out.write(n + 1) || !out.writeBytes(name.data(), n) || !out.write(char{}))
                            return fail("Cannot store traveller name");
                    } else return fail("Missing traveller name");
                }
                return object.captureRegion(out);
            };
            auto measure = FixedWriter::measure(key);
            if (auto s = write(measure); !s) return s;
            auto length = measure.finish();
            if (!length || *length > available) return fail("Traveller state budget exceeded");
            if (!target.allocate(*length)) return fail("Traveller allocation failed");
            FixedWriter out(target.data, target.size, key);
            if (auto s = write(out); !s) return s;
            auto size = out.finish();
            if (!size || *size != target.size) return fail("Traveller changed during capture");
            return {};
        }
        Result<const char*> open(FixedReader& in) const {
            if (!in.valid()) return fail("Invalid traveller state");
            if (!dynamic()) return "";
            unsigned n{};
            if (!in.read(n) || !n || (!GameLimits::dynamic && n > GameLimits::objectNameBytes))
                return fail("Invalid traveller name length");
            auto data = in.readBytes(n);
            if (!data || (*data)[n - 1]) return fail("Incomplete traveller name");
            for (unsigned i = 0; i < n - 1; ++i)
                if (!(*data)[i]) return fail("Invalid traveller name");
            return reinterpret_cast<const char*>(*data);
        }
        Status release(auto& runtime, auto& scenes, Handle id) const {
            if (!dynamic()) return scenes.releaseWorld(runtime, slot);
            if constexpr (requires { runtime.destroyObject(id); }) return runtime.destroyObject(id);
            else return fail("Dynamic travellers unavailable");
        }
        Status wake(auto& runtime, auto& scenes) {
            FixedReader in(state.data, state.size, key, state.size);
            auto name = open(in);
            if (!name) return fail(name.error());
            decltype(runtime.findObject(handle)) object{};
            if (dynamic()) {
                if constexpr (requires { scenes.spawn(runtime, *name); runtime.destroyObject(handle); }) {
                    auto spawn = scenes.spawn(runtime, *name);
                    if (!spawn) return fail(spawn.error());
                    object = *spawn;
                } else return fail("Dynamic travellers unavailable");
            } else {
                if (auto s = scenes.spawnWorld(runtime, slot, false); !s) return s;
                object = scenes.object(runtime, slot);
            }
            if (!object) {
                if (!dynamic()) (void)scenes.releaseWorld(runtime, slot);
                return fail("Traveller spawn missing");
            }
            auto result = object->restoreRegion(in);
            if (result) result = in.finish();
            if (!result) {
                if (auto s = release(runtime, scenes, object->id()); !s) return s;
                return result;
            }
            handle = object->id();
            position = object->transform().position;
            if (!dynamic()) scenes.restoredWorld(runtime, slot);
            return {};
        }
    };
    Entry* head_{};
    unsigned bytes_{}, limit_{GameLimits::streamBytes};

    unsigned available() const { return bytes_ < limit_ ? limit_ - bytes_ : 0; }
    Result<Entry*> insert(Entry*& link, unsigned key, unsigned slot, unsigned region, Handle handle) {
        if (!key || region == none) return fail("Invalid traveller key or region");
        if (sizeof(Entry) > available()) return fail("Traveller state budget exceeded");
        auto* memory = sceneArena().allocate(sizeof(Entry));
        if (!memory) return fail("Traveller allocation failed");
        bytes_ += sizeof(Entry);
        link = ::new (memory) Entry{link, handle, key, slot, region, {}};
        return link;
    }
    void drop(Entry*& link) {
        auto* item = link;
        link = item->next;
        bytes_ -= item->bytes();
        item->~Entry();
        sceneArena().release(item);
    }
    const Entry* lookup(unsigned key) const {
        auto* p = head_;
        while (p && p->key < key) p = p->next;
        return p && p->key == key ? p : nullptr;
    }

  public:
    WorldTravellers() = default;
    WorldTravellers(const WorldTravellers&) = delete;
    WorldTravellers& operator=(const WorldTravellers&) = delete;
    ~WorldTravellers() { clear(); }
    void clear() {
        while (head_) drop(head_);
    }
    void swap(WorldTravellers& other) {
        std::swap(head_, other.head_);
        std::swap(bytes_, other.bytes_);
        std::swap(limit_, other.limit_);
    }
    void limit(unsigned bytes) { limit_ = bytes; }
    unsigned bytes() const { return bytes_; }
    unsigned bytes(unsigned region) const {
        unsigned n{};
        for (auto* p = head_; p; p = p->next)
            if (p->region == region) n += p->bytes();
        return n;
    }
    unsigned saved() const {
        unsigned n{};
        for (auto* p = head_; p; p = p->next)
            if (!p->handle) n += p->bytes();
        return n;
    }
    unsigned count(unsigned region) const {
        unsigned n{};
        for (auto* p = head_; p; p = p->next)
            n += p->region == region && p->handle;
        return n;
    }
    bool owns(unsigned slot) const {
        if (slot == none) return false;
        for (auto* p = head_; p; p = p->next)
            if (p->slot == slot) return true;
        return false;
    }
    Status track(unsigned key, unsigned slot, auto& object, unsigned region) {
        const Handle handle = object.id();
        if (!handle) return fail("Missing traveller");
        auto** link = &head_;
        for (auto* p = head_; p; p = p->next) {
            if (p->key == key || p->handle == handle || (slot != none && p->slot == slot))
                return fail("Duplicate traveller");
            if (p->key < key) link = &p->next;
        }
        auto check = FixedWriter::measure(key);
        if (auto s = object.captureRegion(check); !s) return s;
        auto entry = insert(*link, key, slot, region, handle);
        if (!entry) return fail(entry.error());
        (*entry)->position = object.transform().position;
        return {};
    }
    bool tracked(unsigned key) const { return lookup(key) != nullptr; }
    auto* find(auto& runtime, unsigned key) const {
        auto* p = lookup(key);
        return p && p->handle ? runtime.findObject(p->handle) : nullptr;
    }
    void eachLive(auto visit) const {
        for (auto* p = head_; p; p = p->next)
            if (p->dynamic() && p->handle) visit(p->handle);
    }
    Status update(auto& runtime, auto& scenes, auto nearest, auto resident) {
        // Release departing objects before requesting any new runtime slots.
        for (auto** link = &head_; *link;) {
            auto& item = **link;
            if (item.handle) {
                auto* object = runtime.findObject(item.handle);
                if (!object) {
                    if (item.dynamic()) {
                        drop(*link);
                        continue;
                    }
                    if (auto s = scenes.releaseWorld(runtime, item.slot); !s) return s;
                    item.handle = 0;
                } else {
                    const auto point = object->transform().position;
                    const unsigned region = item.destination(point, nearest);
                    if (region == none) return fail("Invalid traveller region");
                    if (!resident(region)) {
                        Snapshot state;
                        if (auto s = item.capture(*object, state, available()); !s) return s;
                        if (auto s = item.release(runtime, scenes, item.handle); !s) return s;
                        item.handle = 0;
                        item.state.data = std::exchange(state.data, nullptr);
                        item.state.size = state.size;
                        bytes_ += state.size;
                    }
                    item.region = region;
                    item.position = point;
                }
            }
            link = &item.next;
        }
        for (auto* p = head_; p; p = p->next)
            if (p->state.size && resident(p->region)) {
                if (auto s = p->wake(runtime, scenes); !s) return s;
                bytes_ -= p->state.size;
                p->state.clear();
            }
        return {};
    }

    Status write(FixedWriter& out, auto& runtime, auto nearest) const {
        // Sleeping snapshots and registration records are already charged.
        // All live snapshots must also fit together when this save is read.
        if (bytes_ > limit_) return fail("Traveller state budget exceeded");
        unsigned remaining = available();
        unsigned count{};
        for (auto* p = head_; p; p = p->next)
            if (!p->dynamic() || p->state.size || runtime.findObject(p->handle)) ++count;
        if (auto s = out.write(count); !s) return s;
        for (auto* p = head_; p; p = p->next) {
            auto* object = p->handle ? runtime.findObject(p->handle) : nullptr;
            if (!object && p->dynamic() && !p->state.size) continue;
            unsigned region = p->region;
            Snapshot live;
            if (object) {
                region = p->destination(object->transform().position, nearest);
                if (region == none) return fail("Invalid traveller region");
                if (auto s = p->capture(*object, live, remaining); !s) return s;
                remaining -= live.size;
            }
            const auto& state = object ? live : p->state;
            if (!out.write(p->key, p->slot, region, state.size) || !out.writeBytes(state.data, state.size))
                return fail("Cannot store traveller");
        }
        return {};
    }
    Status read(FixedReader& in, auto validate) {
        WorldTravellers pending;
        pending.limit(limit_);
        unsigned count{}, previous{};
        if (!in.read(count) || count > limit_ / sizeof(Entry) || count > in.remaining() / (4 * sizeof(unsigned)))
            return fail("Invalid traveller count");
        // Registration keeps the list ordered, so dynamic saves load in a single pass.
        auto** tail = &pending.head_;
        for (unsigned i = 0; i < count; ++i) {
            unsigned key{}, slot{}, region{}, size{};
            if (!in.read(key, slot, region, size) || key <= previous || region == none ||
                (!size && slot == none) || !validate(key, slot, region) || pending.owns(slot))
                return fail("Invalid traveller entry");
            auto entry = pending.insert(*tail, key, slot, region, 0);
            if (!entry) return fail(entry.error());
            tail = &(*entry)->next;
            previous = key;
            if (!size) continue;
            auto bytes = in.readBytes(size);
            auto& state = (*entry)->state;
            if (!bytes || size > pending.available() || !state.allocate(size)) return fail("Invalid traveller storage");
            std::memcpy(state.data, *bytes, size);
            pending.bytes_ += size;
            FixedReader record(state.data, size, key);
            if (auto name = (*entry)->open(record); !name) return fail(name.error());
        }
        swap(pending);
        return {};
    }
};
} // namespace Alpha::Engine::detail
