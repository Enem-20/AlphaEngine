#include <Alpha/Engine/FrameProfiler.hpp>
#include <new>

namespace {
thread_local bool forwarding{};
struct Forward {
    Forward() { forwarding = true; }
    ~Forward() { forwarding = false; }
};
}

#define ALPHA_HOOK(symbol, args, call) \
    extern "C" void* __real_##symbol args; \
    extern "C" void* __wrap_##symbol args { \
        if (forwarding) return __real_##symbol call; \
        Forward scope; \
        void* result = __real_##symbol call; \
        if (result) Alpha::Engine::FrameProfiler::allocation(size); \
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
