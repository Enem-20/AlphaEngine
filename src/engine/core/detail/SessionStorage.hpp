#pragma once

#include <new>

namespace Alpha::Engine::detail {

// A console session has one statically allocated slot, including its lazy subsystems.
template<class T> struct SessionAllocator {
#if ALPHA_PS1
    inline static bool inUse{};
    static T* allocate() {
        if (inUse) return nullptr;
        alignas(T) static unsigned char storage[sizeof(T)];
        inUse = true;
        return ::new (storage) T;
    }
    static void release(T* value) {
        value->~T();
        inUse = false;
    }
#else
    static T* allocate() { return new (std::nothrow) T; }
    static void release(T* value) { delete value; }
#endif
};

template<class T> struct SessionStorage {
#if ALPHA_PS1
    T* value{};
    T& get() noexcept {
        alignas(T) static unsigned char storage[sizeof(T)];
        if (!value) value = ::new (storage) T;
        return *value;
    }
    ~SessionStorage() { if (value) value->~T(); }
#else
    T instance;
    T* const value = &instance;
    T& get() noexcept { return instance; }
#endif
};

}
