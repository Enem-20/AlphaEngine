#include <Alpha/Engine/FrameProfiler.hpp>
#include <new>
#if ALPHA_WRAP_LIVE
#include "ProfileHeap.hpp"
#endif

namespace {
thread_local bool forwarding{};
struct Forward {
    Forward() { forwarding = true; }
    ~Forward() { forwarding = false; }
};
void request(void* pointer, std::size_t size) noexcept {
    if (!pointer) return;
    Alpha::Engine::FrameProfiler::allocation(size);
#if ALPHA_WRAP_LIVE
    Editor::ProfileHeap::update(pointer, size, true);
#endif
}
}

#define ALPHA_HOOK(symbol, args, call) \
    extern "C" void* __real_##symbol args; \
    extern "C" void* __wrap_##symbol args { \
        if (forwarding) return __real_##symbol call; \
        Forward scope; \
        void* result = __real_##symbol call; \
        request(result, size); \
        return result; \
    }

#define ALPHA_HOOKS(name, code) \
    ALPHA_HOOK(name##code, (std::size_t size), (size)) \
    ALPHA_HOOK(name##code##RKSt9nothrow_t, (std::size_t size, const std::nothrow_t& tag), (size, tag)) \
    ALPHA_HOOK(name##code##St11align_val_t, (std::size_t size, std::align_val_t align), (size, align)) \
    ALPHA_HOOK(name##code##St11align_val_tRKSt9nothrow_t, \
        (std::size_t size, std::align_val_t align, const std::nothrow_t& tag), (size, align, tag))

#define ALPHA_ALLOCATIONS(code) ALPHA_HOOKS(_Znw, code) ALPHA_HOOKS(_Zna, code)
ALPHA_ALLOCATIONS(ALPHA_SIZE_CODE)

#if ALPHA_WRAP_LIVE
#define ALPHA_RELEASE(symbol, args, call) \
    extern "C" void __real_##symbol args noexcept; \
    extern "C" void __wrap_##symbol args noexcept { \
        Editor::ProfileHeap::update(pointer, 0, false); \
        __real_##symbol call; \
    }

#define ALPHA_RELEASES(name, code) \
    ALPHA_RELEASE(name, (void* pointer), (pointer)) \
    ALPHA_RELEASE(name##code, (void* pointer, std::size_t size), (pointer, size)) \
    ALPHA_RELEASE(name##St11align_val_t, (void* pointer, std::align_val_t align), (pointer, align)) \
    ALPHA_RELEASE(name##code##St11align_val_t, (void* pointer, std::size_t size, std::align_val_t align), \
        (pointer, size, align)) \
    ALPHA_RELEASE(name##RKSt9nothrow_t, (void* pointer, const std::nothrow_t& tag), (pointer, tag)) \
    ALPHA_RELEASE(name##St11align_val_tRKSt9nothrow_t, \
        (void* pointer, std::align_val_t align, const std::nothrow_t& tag), (pointer, align, tag))

#define ALPHA_DEALLOCATIONS(code) ALPHA_RELEASES(_ZdlPv, code) ALPHA_RELEASES(_ZdaPv, code)
ALPHA_DEALLOCATIONS(ALPHA_SIZE_CODE)
#endif
