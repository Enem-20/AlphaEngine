#pragma once

#include <Alpha/Engine/FixedResources.hpp>
#include <Alpha/Engine/GameAssets.hpp>
#include <Alpha/Engine/GameLimits.hpp>
#include <cstring>
#include <type_traits>
#if !ALPHA_PS1
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#endif

namespace Alpha::Engine {

template<class T> using GameHandle = FixedHandle<T>;

namespace fixed_detail {

#if ALPHA_PS1
template<unsigned> class GrowingStore;
#else
template<unsigned Initial>
class GrowingStore {
    struct Slot {
        void* object{};
        const void* type{};
        const char* name{};
        void (*destroy)(void*) noexcept {};
        unsigned hash{}, generation{}, size{}, head{~0u}, next{~0u};
    };
    Slot* slots_{};
    unsigned capacity_{}, size_{}, first_{~0u};
    std::size_t used_{};

    bool grow() noexcept {
        if (capacity_ > ~0u / 2) return false;
        const unsigned next = capacity_ ? capacity_ * 2 : (Initial ? Initial : 1);
        if (next > ~std::size_t{} / sizeof(Slot)) return false;
        auto* slots = new (std::nothrow) Slot[next];
        if (!slots) return false;
        for (unsigned i = 0; i < capacity_; ++i) {
            slots[i] = slots_[i];
            slots[i].head = ~0u;
        }
        for (unsigned i = 0; i < capacity_; ++i) {
            auto& head = slots[slots[i].hash % next].head;
            slots[i].next = head;
            head = i;
        }
        for (unsigned i = capacity_; i + 1 < next; ++i) slots[i].next = i + 1;
        delete[] slots_;
        slots_ = slots;
        first_ = capacity_;
        capacity_ = next;
        return true;
    }

public:
    GrowingStore() noexcept = default;
    GrowingStore(const GrowingStore&) = delete;
    GrowingStore& operator=(const GrowingStore&) = delete;
    ~GrowingStore() { clear(); delete[] slots_; }
    unsigned size() const noexcept { return size_; }
    std::size_t usedBytes() const noexcept { return used_; }
    std::size_t capacityBytes() const noexcept { return used_; }
    unsigned generation(unsigned index) const noexcept { return slots_[index].generation; }

    unsigned find(const char* name) const noexcept {
        if (!size_ || !name || !*name) return ~0u;
        const unsigned key = hash(name);
        for (unsigned i = slots_[key % capacity_].head; i != ~0u; i = slots_[i].next)
            if (slots_[i].hash == key && !std::strcmp(name, slots_[i].name)) return i;
        return ~0u;
    }

    template<class T> T* address(unsigned index) const noexcept {
        if (index >= capacity_ || slots_[index].type != &resourceToken<T>) return nullptr;
        return static_cast<T*>(slots_[index].object);
    }

    template<class T, class... Args>
    [[nodiscard]] Result<unsigned> insert(const char* name, Args&&... args) {
        if (!name || !*name) return fail("Invalid resource name");
        if (find(name) != ~0u) return fail("Duplicate resource name");
        if (first_ == ~0u && !grow()) return fail("Cannot grow resource table");
        const auto length = std::strlen(name);
        if (length >= ~std::size_t{} - sizeof(T)) return fail("Resource name too long");
        constexpr auto alignment = std::align_val_t(alignof(T) < alignof(void*) ? alignof(void*) : alignof(T));
        auto* memory = ::operator new(sizeof(T) + length + 1, alignment, std::nothrow);
        if (!memory) return fail("Insufficient resource storage");
        char* key = static_cast<char*>(memory) + sizeof(T);
        std::memcpy(key, name, length + 1);
        const unsigned index = first_;
        auto& slot = slots_[index];
        first_ = slot.next;
        slot.name = key;
        slot.object = ::new (memory) T(static_cast<Args&&>(args)...);
        slot.type = &resourceToken<T>;
        slot.destroy = [](void* object) noexcept {
            static_cast<T*>(object)->~T();
            ::operator delete(object, alignment);
        };
        slot.hash = hash(key);
        slot.size = sizeof(T);
        if (++slot.generation == 0) ++slot.generation;
        auto& head = slots_[slot.hash % capacity_].head;
        slot.next = head;
        head = index;
        ++size_;
        used_ += sizeof(T);
        return index;
    }

    void erase(unsigned index) noexcept {
        auto& slot = slots_[index];
        auto* link = &slots_[slot.hash % capacity_].head;
        while (*link != index) link = &slots_[*link].next;
        *link = slot.next;
        slot.destroy(slot.object);
        slot.type = nullptr;
        slot.next = first_;
        first_ = index;
        used_ -= slot.size;
        --size_;
    }

    void clear() noexcept {
        for (unsigned i = 0; i < capacity_; ++i)
            while (slots_[i].head != ~0u) erase(slots_[i].head);
    }
};
#endif

}

namespace detail {
template<unsigned Slots, unsigned Bytes, unsigned NameBytes>
using ResourceStorage = std::conditional_t<GameLimits::dynamic, fixed_detail::GrowingStore<Slots>,
                                           fixed_detail::FixedStore<Slots, Bytes, NameBytes>>;
using SceneCache = fixed_detail::ResourceCache<ResourceStorage<GameLimits::resources, GameLimits::resourceBytes, 96>, true>;

template<bool Packed, class Path, class Fn>
auto resourcePath(const Path& path, Fn&& fn) -> decltype(fn(static_cast<const char*>(nullptr))) {
    if constexpr (requires { path.lexically_normal().generic_u8string(); }) {
        const auto key = (Packed ? path.lexically_normal() : path).generic_u8string();
        if (key.empty() || key.find(char8_t{}) != key.npos) return fail("Invalid resource path");
        return resourcePath<Packed>(reinterpret_cast<const char*>(key.c_str()), fn);
    } else if constexpr (requires { path.data(); path.size(); } && !requires { path.c_str(); }) {
        if (!path.data() || !path.size()) return fail("Missing resource path");
#if ALPHA_PS1
        char key[96]{};
        if (path.size() >= sizeof(key)) return fail("Resource path too long");
        std::memcpy(key, path.data(), path.size());
        if (std::strlen(key) != path.size()) return fail("Invalid resource path");
        return resourcePath<Packed>(key, fn);
#else
        return resourcePath<Packed>(std::string(path.data(), path.size()), fn);
#endif
    } else {
        const char* key;
        if constexpr (requires { path.c_str(); path.size(); }) {
            key = path.c_str();
            if (std::strlen(key) != path.size()) return fail("Invalid resource path");
        } else key = path;
        if (!key || !*key) return fail("Missing resource path");
        if constexpr (Packed) {
            for (const char* segment = key, *p = key; ; ++p) {
                if (*p == '\\' || *p == ':') return fail("Invalid game path");
                if (*p && *p != '/') continue;
                const auto length = p - segment;
                if (!length || (segment[0] == '.' && (length == 1 || (length == 2 && segment[1] == '.'))))
                    return fail("Invalid game path");
                if (!*p) break;
                segment = p + 1;
            }
        }
        return fn(key);
    }
}

class SceneResources {
public:
    struct State {
        SceneCache cache;
        unsigned revision{1};
        unsigned assetVersion{};
        bool closed{};
#if ALPHA_PS1
        State* next{};
        unsigned generation{};
#else
        std::mutex mutex;
        std::shared_mutex lifetime;
#endif
        auto locked(auto&& fn) {
#if !ALPHA_PS1
            std::lock_guard lock(mutex);
#endif
            return fn(cache);
        }
    };

#if ALPHA_PS1
    using Storage = State*;
    struct Binding {
        State* address{};
        unsigned generation{};
        Storage lock() const noexcept {
            for (auto* state = live_; state; state = state->next)
                if (state == address && generation == state->generation) return state;
            return nullptr;
        }
    };
#else
    using Storage = std::shared_ptr<State>;
    using Binding = std::weak_ptr<State>;
#endif

    struct Guard {
        Storage state;
#if !ALPHA_PS1
        std::shared_lock<std::shared_mutex> lifetime;
#endif
        explicit Guard(const Binding& binding) : state(binding.lock()) {
#if !ALPHA_PS1
            if (state) lifetime = std::shared_lock(state->lifetime);
#endif
        }
        explicit operator bool() const noexcept {
            return state && !state->closed;
        }
    };

    SceneResources(const SceneResources&) = delete;
    SceneResources& operator=(const SceneResources&) = delete;
#if ALPHA_PS1
    SceneResources() noexcept {
        storage_.generation = ++sequence_;
        storage_.next = live_;
        live_ = &storage_;
    }
    ~SceneResources() {
        auto** link = &live_;
        while (*link != &storage_) link = &(*link)->next;
        *link = storage_.next;
    }
    Binding bind() noexcept { return {&storage_, storage_.generation}; }
    void close() noexcept { storage_.closed = true; }
#else
    SceneResources() = default;
    void swap(SceneResources& other) noexcept { state_.swap(other.state_); }
    ~SceneResources() { close(); }
    void close() {
        std::unique_lock lock(state_->lifetime);
        state_->closed = true;
    }
    Binding bind() noexcept { return state_; }
#endif

    template<class T> T* get(GameHandle<T> handle) const noexcept {
        return state_->locked([&](SceneCache& cache) { return cache.get(handle); });
    }

private:
#if ALPHA_PS1
    inline static State* live_{};
    inline static unsigned sequence_{};
    State storage_;
    Storage state_ = &storage_;
#else
    Storage state_ = std::make_shared<State>();
#endif
};

}

template<unsigned Slots = GameLimits::resources, unsigned Bytes = GameLimits::resourceBytes, unsigned NameBytes = 96>
using GameResources = fixed_detail::ResourceCache<detail::ResourceStorage<Slots, Bytes, NameBytes>>;

}
