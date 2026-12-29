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
        // Roots are ordered by key. Descendants immediately follow their root
        // and inherit its destination, including in the on-disk representation.
        bool child() const { return region == none; }
        Entry* after() const {
            auto* p = next;
            while (p && p->child()) p = p->next;
            return p;
        }
        auto members(auto& runtime) const {
            return [this, &runtime](auto visit) {
                const auto* end = after();
                for (auto* p = this; p != end; p = p->next)
                    if (p->handle)
                        if (auto* object = runtime.findObject(p->handle)) visit(*object);
            };
        }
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
                        if (!out.tryWrite(n + 1) || !out.writeBytes(name.data(), n) || !out.tryWrite(char{}))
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
            if (!in.tryRead(n) || !n || (!GameLimits::dynamic && n > GameLimits::objectNameBytes))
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
            // A failed restore is cleaned up with the rest of the group.
            handle = object->id();
            if (auto s = object->restoreRegion(in); !s) return s;
            if (auto s = in.finish(); !s) return s;
            position = object->transform().position;
            return {};
        }
    };
    Entry* head_{};
    unsigned bytes_{}, limit_{GameLimits::streamBytes};

    unsigned available() const { return bytes_ < limit_ ? limit_ - bytes_ : 0; }
    Result<Entry*> insert(Entry*& link, unsigned key, unsigned slot, unsigned region, Handle handle) {
        if (!key || (slot == none && region == none)) return fail("Invalid traveller key or region");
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
        for (auto* p = head_; p; p = p->next)
            if (p->key == key) return p;
        return nullptr;
    }
    Entry** before(unsigned key) {
        auto** link = &head_;
        while (*link && ((*link)->child() || (*link)->key < key)) link = &(*link)->next;
        return link;
    }

    Status add(Entry*& link, unsigned key, unsigned slot, auto& object, unsigned region) {
        const Handle handle = object.id();
        if (!handle) return fail("Missing traveller");
        for (auto* p = head_; p; p = p->next)
            if (p->key == key || p->handle == handle || (slot != none && p->slot == slot))
                return fail("Duplicate traveller");
        auto check = FixedWriter::measure(key);
        if (auto s = object.captureRegion(check); !s) return s;
        auto entry = insert(link, key, slot, region, handle);
        if (!entry) return fail(entry.error());
        (*entry)->position = object.transform().position;
        return {};
    }

    void discardStates(Entry* root) {
        auto* end = root->after();
        for (auto* p = root; p != end; p = p->next) {
            bytes_ -= p->state.size;
            p->state.clear();
        }
    }
    static Status release(Entry* root, auto& runtime, auto& scenes) {
        auto* end = root->after();
        for (auto* p = root; p != end; p = p->next) {
            if (!p->handle) continue;
            if (auto s = p->release(runtime, scenes, p->handle); !s) return s;
            p->handle = 0;
        }
        return {};
    }
    static Status spawn(Entry* root, auto& runtime, auto& scenes) {
        auto* end = root->after();
        for (auto* p = root; p != end; p = p->next)
            if (p->state.size && !p->handle)
                if (auto s = p->wake(runtime, scenes); !s) return s;
        return {};
    }
    void publish(Entry* root, auto& runtime, auto& scenes) {
        auto* end = root->after();
        for (auto* p = root; p != end; p = p->next)
            if (!p->dynamic() && p->handle) scenes.restoredWorld(runtime, p->slot);
        discardStates(root);
    }

    // Capture every member before releasing the first handle. The snapshots
    // also let us rebuild a released prefix if a scene rejects a later release.
    Status sleep(Entry* root, auto& runtime, auto& scenes, unsigned region) {
        auto* end = root->after();
        for (auto* p = root; p != end; p = p->next) {
            if (!p->handle) continue;
            Snapshot state;
            auto* object = runtime.findObject(p->handle);
            if (auto s = p->capture(*object, state, available()); !s) {
                discardStates(root);
                return s;
            }
            p->state.data = std::exchange(state.data, nullptr);
            p->state.size = state.size;
            bytes_ += state.size;
        }
        auto s = release(root, runtime, scenes);
        if (!s) {
            const Vec3 previous = root->position;
            if (auto rebuilt = spawn(root, runtime, scenes); !rebuilt) {
                // Retain the complete snapshots if even rollback fails.
                root->region = region;
                (void)release(root, runtime, scenes);
                return rebuilt;
            }
            root->position = previous;
            publish(root, runtime, scenes);
        }
        return s;
    }
    Status wake(Entry* root, auto& runtime, auto& scenes, auto& assets) {
        if (assets.pending(root->key)) return {};
        auto prepare = [&]() -> Result<bool> {
            if (auto s = spawn(root, runtime, scenes); !s) return fail(s.error());
            return assets.wake(root->key, root->region, root->members(runtime));
        };
        auto ready = prepare();
        if (ready && *ready) {
            publish(root, runtime, scenes);
            return {};
        }
        if (!ready) assets.drop(root->key);
        if (auto s = release(root, runtime, scenes); !s) return s;
        if (!ready) return fail(ready.error());
        return {};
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
        unsigned n{}, current = none;
        for (auto* p = head_; p; p = p->next) {
            if (!p->child()) current = p->region;
            if (current == region) n += p->bytes();
        }
        return n;
    }
    unsigned saved() const {
        unsigned n{};
        for (auto* p = head_; p; p = p->next)
            if (!p->handle) n += p->bytes();
        return n;
    }
    unsigned count(unsigned region) const {
        unsigned n{}, current = none;
        for (auto* p = head_; p; p = p->next) {
            if (!p->child()) current = p->region;
            n += current == region && p->handle;
        }
        return n;
    }
    bool owns(unsigned slot) const {
        if (slot == none) return false;
        for (auto* p = head_; p; p = p->next)
            if (p->slot == slot) return true;
        return false;
    }
    Status track(unsigned key, unsigned slot, auto& object, unsigned region) {
        if (region == none) return fail("Invalid traveller region");
        return add(*before(key), key, slot, object, region);
    }
    Status follow(unsigned key, unsigned slot, auto& runtime, auto& scenes, auto slots, auto nearest) {
        auto* root = scenes.object(runtime, slot);
        if (!root) return fail("Traveller is not loaded");
        if constexpr (!requires { scenes.parent(slot); })
            return track(key, slot, *root, nearest(root->transform().position));
        else {
            if (scenes.parent(slot) >= 0) return fail("Follow the root of the hierarchy");
            // Use the staged list itself as the breadth-first queue. No
            // recursion or whole-scene scratch allocation, even for deep trees.
            WorldTravellers pending;
            pending.limit(available());
            if (auto s = pending.track(key, slot, *root, nearest(root->transform().position)); !s) return s;
            const auto& level = scenes.currentLevel();
            auto** tail = &pending.head_->next;
            for (auto* parent = pending.head_; parent; parent = parent->next) {
                if (owns(parent->slot)) return fail("Duplicate traveller");
                for (unsigned i = 0; i < level.count; ++i) {
                    if (scenes.parent(i) != int(parent->slot)) continue;
                    bool managed = false;
                    for (unsigned member : slots) managed |= member == i;
                    auto* child = managed ? scenes.object(runtime, i) : nullptr;
                    if (!child) return fail("Traveller hierarchy must be loaded in one streamed region");
                    if (auto s = pending.add(*tail, level.sourceIds[i], i, *child, none); !s) return s;
                    tail = &(*tail)->next;
                }
            }
            auto** link = before(key);
            *tail = *link;
            *link = std::exchange(pending.head_, nullptr);
            bytes_ += pending.bytes_;
            return {};
        }
    }
    bool tracked(unsigned key) const { return lookup(key) != nullptr; }
    auto* find(auto& runtime, unsigned key) const {
        auto* p = lookup(key);
        return p && p->handle && !p->state.size ? runtime.findObject(p->handle) : nullptr;
    }
    void eachLive(auto visit) const {
        for (auto* p = head_; p; p = p->next)
            if (p->dynamic() && p->handle) visit(p->handle);
    }
    void syncTransforms(auto& runtime, auto& scenes) const {
        if constexpr (requires { scenes.sync(runtime); }) {
            for (auto* p = head_; p; p = p->next)
                if (p->child() && p->handle) {
                    scenes.sync(runtime);
                    break;
                }
        }
    }
    Status sync(auto& runtime, auto& scenes, auto nearest, auto& assets) {
        syncTransforms(runtime, scenes);
        for (auto* root = head_; root; root = root->after()) {
            if (!root->handle || root->state.size) continue;
            auto* object = runtime.findObject(root->handle);
            if (!object) continue;
            const unsigned region = root->destination(object->transform().position, nearest);
            if (region == none) return fail("Invalid traveller region");
            if (auto s = assets.sync(root->key, region, root->members(runtime)); !s) return s;
        }
        return {};
    }
    Status update(auto& runtime, auto& scenes, auto nearest, auto resident, auto& assets) {
        // Release departing objects before requesting any new runtime slots.
        for (auto** link = &head_; *link;) {
            auto* root = *link;
            auto* end = root->after();
            if (root->state.size) {
                // Retry an interrupted rollback before considering a wake.
                if (auto s = release(root, runtime, scenes); !s) return s;
                if (!resident(root->region)) assets.drop(root->key);
            } else if (root->handle || root->next != end) {
                auto* object = runtime.findObject(root->handle);
                if (!object) {
                    assets.drop(root->key);
                    if (root->dynamic()) {
                        drop(*link);
                        continue;
                    }
                    if (auto s = release(root, runtime, scenes); !s) return s;
                } else {
                    for (auto* p = root->next; p != end; p = p->next) {
                        if (!p->handle || runtime.findObject(p->handle)) continue;
                        if (auto s = scenes.releaseWorld(runtime, p->slot); !s) return s;
                        p->handle = 0;
                    }
                    const auto point = object->transform().position;
                    const unsigned region = root->destination(point, nearest);
                    if (region == none) return fail("Invalid traveller region");
                    if (!resident(region)) {
                        if (auto s = sleep(root, runtime, scenes, region); !s) return s;
                        assets.drop(root->key);
                    }
                    root->region = region;
                    root->position = point;
                }
            }
            do { link = &(*link)->next; } while (*link != end);
        }
        for (auto* root = head_; root; root = root->after())
            if (root->state.size && resident(root->region))
                if (auto s = wake(root, runtime, scenes, assets); !s) return s;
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
        bool deleted{};
        for (auto* p = head_; p; p = p->next) {
            auto* object = p->handle && !p->state.size ? runtime.findObject(p->handle) : nullptr;
            if (!p->child()) deleted = !object && !p->state.size;
            if (deleted && p->dynamic()) continue;
            unsigned region = p->region;
            Snapshot live;
            if (object && !deleted) {
                if (!p->child()) region = p->destination(object->transform().position, nearest);
                if (!p->child() && region == none) return fail("Invalid traveller region");
                if (auto s = p->capture(*object, live, remaining); !s) return s;
                remaining -= live.size;
            }
            const auto& state = object ? live : p->state;
            if (!out.tryWrite(p->key, p->slot, region, state.size) || !out.writeBytes(state.data, state.size))
                return fail("Cannot store traveller");
        }
        return {};
    }
    Status read(FixedReader& in, auto validate) {
        WorldTravellers pending;
        pending.limit(limit_);
        unsigned count{}, previous{};
        if (!in.tryRead(count) || count > limit_ / sizeof(Entry) || count > in.remaining() / (4 * sizeof(unsigned)))
            return fail("Invalid traveller count");
        // The reserved region value marks an authored descendant. Single
        // object saves from earlier versions have the same wire format.
        Entry* root{};
        auto** tail = &pending.head_;
        for (unsigned i = 0; i < count; ++i) {
            unsigned key{}, slot{}, region{}, size{};
            if (!in.tryRead(key, slot, region, size)) return fail("Truncated traveller entry");
            const bool child = region == none;
            if ((child && (!root || root->dynamic() || slot == none || (!root->state.size && size))) ||
                (!child && key <= previous) || (!size && slot == none) ||
                !validate(key, slot, child ? root->region : region) || pending.owns(slot))
                return fail("Invalid traveller entry");
            auto entry = pending.insert(*tail, key, slot, region, 0);
            if (!entry) return fail(entry.error());
            tail = &(*entry)->next;
            if (!child) {
                root = *entry;
                previous = key;
            }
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
