#pragma once

#include <Alpha/Engine/FixedArchive.hpp>
#include <Alpha/Engine/GameAssets.hpp>
#include <cstddef>
#include <new>
#include <type_traits>

namespace Alpha::Engine {

namespace fixed_detail {
template<class, bool Mount = false> class ResourceCache;
template<class T> inline constexpr unsigned char resourceToken{};
}

template<class T>
class FixedHandle {
    template<class, bool> friend class fixed_detail::ResourceCache;
    const void* owner_{};
    unsigned index_{}, generation_{};
    FixedHandle(const void* owner, unsigned index, unsigned generation)
        : owner_(owner), index_(index), generation_(generation) {}
public:
    FixedHandle() = default;
    bool operator==(const FixedHandle&) const = default;
};

namespace fixed_detail {

template<unsigned Slots, unsigned Bytes, unsigned NameBytes>
class FixedStore {
    static_assert(Slots > 0 && NameBytes > 1);
    struct Slot {
        const void* type{};
        void (*destroy)(void*) noexcept {};
        unsigned hash{}, generation{}, offset{}, size{}, next{Slots};
        char name[NameBytes]{};
    };

    struct Key {
        unsigned hash, length;
        static Key make(const char* name) noexcept {
            unsigned length = 0, hash = 2166136261u;
            if (name) {
                while (length < NameBytes && name[length])
                    hash = fixed_detail::mix(hash, static_cast<unsigned char>(name[length++]));
            }
            return {hash, length < NameBytes ? length : 0};
        }
    };

    unsigned lookup(const char* name, Key key) const noexcept {
        if (!key.length) return Slots;
        unsigned first = Slots, index = key.hash % Slots;
        for (unsigned probe = 0; probe < Slots; ++probe) {
            const Slot& slot = slots_[index];
            if (!slot.type) {
                if (first == Slots) first = index;
                if (!slot.generation) break;
            } else if (slot.hash == key.hash) {
                unsigned i = 0;
                while (i < key.length && slot.name[i] == name[i]) ++i;
                if (i == key.length && !slot.name[i]) return index;
            }
            if (++index == Slots) index = 0;
        }
        return first;
    }

    void release(unsigned index) noexcept {
        auto& slot = slots_[index];
        if (slot.destroy) slot.destroy(data_ + slot.offset);
        slot.type = nullptr;
        used_ -= slot.size;
        --size_;
    }

    unsigned* reserve(unsigned size, unsigned alignment, unsigned& offset) noexcept {
        if (!data_ || capacity_ - used_ < size) return nullptr;
        unsigned* link = &first_;
        unsigned start = 0;
        for (;;) {
            unsigned end = *link == Slots ? capacity_ : slots_[*link].offset;
            const unsigned pad = -reinterpret_cast<std::size_t>(data_ + start) & (alignment - 1u);
            if (pad <= end - start && size <= end - start - pad) {
                offset = start + pad;
                return link;
            }
            if (*link == Slots) return nullptr;
            auto& occupied = slots_[*link];
            start = occupied.offset + occupied.size;
            link = &occupied.next;
        }
    }

public:
    FixedStore() noexcept requires (Bytes != 0) : data_(storage_), capacity_(Bytes) {}
    FixedStore(void* storage, unsigned capacity) noexcept requires (Bytes == 0)
        : data_(static_cast<unsigned char*>(storage)), capacity_(storage ? capacity : 0) {}
    FixedStore(const FixedStore&) = delete;
    FixedStore& operator=(const FixedStore&) = delete;
    ~FixedStore() { clear(); }

    unsigned size() const noexcept { return size_; }
    unsigned usedBytes() const noexcept { return used_; }
    unsigned capacityBytes() const noexcept { return capacity_; }

    unsigned find(const char* name) const noexcept {
        const auto index = lookup(name, Key::make(name));
        return index < Slots && slots_[index].type ? index : ~0u;
    }

    template<class T> T* address(unsigned index) const noexcept {
        if (index >= Slots || slots_[index].type != &resourceToken<T>) return nullptr;
        return std::launder(reinterpret_cast<T*>(data_ + slots_[index].offset));
    }

    unsigned generation(unsigned index) const noexcept { return slots_[index].generation; }

    template<class T, class... Args> [[nodiscard]] Result<unsigned> insert(const char* name, Args&&... args) {
        const auto key = Key::make(name);
        if (!key.length) return fail("Invalid resource name");
        const unsigned index = lookup(name, key);
        if (index == Slots) return fail("Resource table full");
        auto& slot = slots_[index];
        if (slot.type) return fail("Duplicate resource name");
        unsigned* link = reserve(sizeof(T), alignof(T), slot.offset);
        if (!link) return fail("Insufficient contiguous resource storage");
        ::new (static_cast<void*>(data_ + slot.offset)) T(static_cast<Args&&>(args)...);
        slot.type = &resourceToken<T>;
        if constexpr (std::is_trivially_destructible_v<T>) slot.destroy = nullptr;
        else slot.destroy = [](void* object) noexcept { static_cast<T*>(object)->~T(); };
        slot.hash = key.hash;
        if (++slot.generation == 0) ++slot.generation;
        slot.size = sizeof(T);
        slot.next = *link;
        *link = index;
        for (unsigned i = 0; i <= key.length; ++i) slot.name[i] = name[i];
        used_ += slot.size;
        ++size_;
        return index;
    }

    void erase(unsigned index) noexcept {
        auto* link = &first_;
        while (*link != index) link = &slots_[*link].next;
        *link = slots_[index].next;
        release(index);
    }

    void clear() noexcept {
        while (first_ != Slots) {
            const auto index = first_;
            first_ = slots_[index].next;
            release(index);
        }
    }

private:
    alignas(std::max_align_t) unsigned char storage_[Bytes ? Bytes : 1];
    unsigned char* data_;
    unsigned capacity_{}, used_{}, size_{}, first_{Slots};
    Slot slots_[Slots]{};
};

template<class Store, bool Mount>
class ResourceCache {
    Store store_;
public:
    ResourceCache() noexcept = default;
    ResourceCache(void* storage, unsigned capacity) noexcept
        requires std::is_constructible_v<Store, void*, unsigned> : store_(storage, capacity) {}
    ResourceCache(const ResourceCache&) = delete;
    ResourceCache& operator=(const ResourceCache&) = delete;
    unsigned size() const noexcept { return store_.size(); }
    bool contains(const char* name) const noexcept { return store_.find(name) != ~0u; }
    auto usedBytes() const noexcept { return store_.usedBytes(); }
    auto capacityBytes() const noexcept { return store_.capacityBytes(); }

    template<class T, class... Args>
    [[nodiscard]] Result<FixedHandle<T>> emplace(const char* name, Args&&... args) {
        static_assert(!std::is_array_v<T> && std::is_same_v<std::remove_cv_t<T>, T>);
        static_assert(std::is_nothrow_constructible_v<T, Args...> && std::is_nothrow_destructible_v<T>);
        static_assert(sizeof(T) <= ~0u && alignof(T) <= ~0u);
        auto index = store_.template insert<T>(name, static_cast<Args&&>(args)...);
        if (!index) return fail(index.error());
        return FixedHandle<T>{this, *index, store_.generation(*index)};
    }

    template<class T> [[nodiscard]] Result<FixedHandle<T>> add(const char* name, const T& value) {
        return emplace<T>(name, value);
    }

    template<class T> [[nodiscard]] Result<FixedHandle<T>> handle(const char* name) const {
        const auto index = store_.find(name);
        if (!store_.template address<T>(index)) return fail("Unknown resource name or type");
        return FixedHandle<T>{this, index, store_.generation(index)};
    }

    template<class T> [[nodiscard]] const T* get(FixedHandle<T> handle) const noexcept {
        if (handle.owner_ != this) return nullptr;
        auto* object = store_.template address<T>(handle.index_);
        return object && store_.generation(handle.index_) == handle.generation_ ? object : nullptr;
    }

    template<class T> [[nodiscard]] T* get(FixedHandle<T> handle) noexcept {
        return const_cast<T*>(static_cast<const ResourceCache&>(*this).get(handle));
    }

    template<class T> [[nodiscard]] Result<T*> load(const char* name) {
        const auto index = store_.find(name);
        if (auto* object = store_.template address<T>(index)) return object;
        if constexpr (Mount && requires(T& value, GameAssets& archive) { value.load(archive, name); }) {
            if (index != ~0u || !name || !*name) return fail("Invalid resource name or type");
            return mountMissing<T>(name);
        }
        return fail("Unknown resource name or type");
    }

    template<class T, class Path> requires (Mount && requires(const Path& p) { p.c_str(); p.size(); })
    [[nodiscard]] Result<T*> load(const Path& name) {
        if (std::strlen(name.c_str()) != name.size()) return fail("Invalid resource name");
        return load<T>(name.c_str());
    }

    template<class T, class Path> requires (Mount && requires(const Path& p) { p.lexically_normal().generic_u8string(); })
    [[nodiscard]] Result<T*> load(const Path& path) {
        const auto key = path.lexically_normal().relative_path().generic_u8string();
        if (key.find(char8_t{}) != key.npos) return fail("Invalid asset path");
        return load<T>(reinterpret_cast<const char*>(key.c_str()));
    }

    template<class T> [[nodiscard]] Result<const T*> load(const char* name) const {
        if (auto* object = store_.template address<T>(store_.find(name))) return object;
        return fail("Unknown resource name or type");
    }

    template<class T, class... Args>
    [[nodiscard]] Result<T*> load(GameAssets& assets, const char* path, Args&&... args) {
        const unsigned index = store_.find(path);
        if (index != ~0u) {
            if (auto* existing = store_.template address<T>(index)) return existing;
            return fail("Resource type mismatch");
        }
        return loadMissing<T>(assets, path, static_cast<Args&&>(args)...);
    }

private:
    template<class T>
#if !ALPHA_PS1
    [[gnu::cold]]
#endif
    Result<T*> mountMissing(const char* name) {
        GameAssets archive;
        if (auto status = archive.open(); !status) return fail(status.error());
        return loadMissing<T>(archive, name);
    }

    template<class T, class... Args>
#if !ALPHA_PS1
    [[gnu::cold]]
#endif
    Result<T*> loadMissing(GameAssets& assets, const char* path, Args&&... args) {
        auto created = emplace<T>(path, static_cast<Args&&>(args)...);
        if (!created) return fail(created.error());
        auto* object = get(*created);
        if (auto loaded = object->load(assets, path); !loaded) {
            store_.erase(created->index_);
            return fail(loaded.error());
        }
        return object;
    }

public:
    template<class T, class Path, class... Args>
        requires requires(const Path& p) { p.lexically_normal().relative_path().generic_u8string(); }
    [[nodiscard]] Result<T*> load(GameAssets& assets, const Path& path, Args&&... args) {
        const auto key = path.lexically_normal().relative_path().generic_u8string();
        if (key.find(char8_t{}) != key.npos) return fail("Invalid asset path");
        return load<T>(assets, reinterpret_cast<const char*>(key.c_str()), static_cast<Args&&>(args)...);
    }

    template<class T> [[nodiscard]] Result<unsigned> save(const char* name, void* buffer, unsigned capacity) const {
        auto value = load<T>(name);
        if (!value) return fail("Unknown resource name or type");
        return saveFixed(buffer, capacity, **value);
    }

    template<class T> [[nodiscard]] Result<FixedHandle<T>> restore(const char* name, const void* data, unsigned size,
                                                                    unsigned maxDynamicBytes = ~0u) {
        const auto index = store_.find(name);
        if (auto* existing = store_.template address<T>(index)) {
            if (!loadFixed(data, size, *existing, maxDynamicBytes)) return fail("Invalid resource archive");
            return FixedHandle<T>{this, index, store_.generation(index)};
        }
        auto resource = emplace<T>(name);
        if (!resource) return resource;
        if (loadFixed(data, size, *get(*resource), maxDynamicBytes)) return resource;
        store_.erase(resource->index_);
        return fail("Invalid resource archive");
    }

    [[nodiscard]] Status remove(const char* name) {
        const unsigned index = store_.find(name);
        if (index == ~0u) return fail("Unknown resource name");
        store_.erase(index);
        return {};
    }

    [[nodiscard]] Status unload(const char* name) requires Mount { return remove(name); }

    void clear() noexcept { store_.clear(); }
};

}

template<unsigned Slots, unsigned Bytes = 0, unsigned NameBytes = 48>
using FixedResources = fixed_detail::ResourceCache<fixed_detail::FixedStore<Slots, Bytes, NameBytes>>;

}
