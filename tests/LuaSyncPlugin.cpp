#include <Alpha/Engine/Module.hpp>

#include <atomic>
#include <new>
#include <thread>

using namespace Alpha::Engine;

namespace {

int score(const NativeValue*) noexcept { return 0; }

NativeValue next(void*, const NativeValue*) noexcept {
    static std::atomic_flag active;
    static std::int64_t ticket{};
    if (active.test_and_set(std::memory_order_acquire))
        return {.kind = NativeKind::Error, .text = "overlap", .length = 7};
    const auto value = ++ticket;
    for (int i = 0; i < 16; ++i) std::this_thread::yield();
    active.clear(std::memory_order_release);
    return {.kind = NativeKind::Integer, .integer = value};
}

NativeValue reject(void*, const NativeValue*) noexcept {
    return {.kind = NativeKind::Error, .text = "rejected", .length = 8};
}

constexpr NativeFunction methods[]{{"next", NativeOp::Static, 0, score, next}};
constexpr NativeType counter{"Counter", methods, 1};
constexpr NativeFunction member{"next", NativeOp::Method, 0, score, next};
constexpr NativeType handle{"CounterService", &member, 1};
NativeValue accessor(void*, const NativeValue*) noexcept {
    static int moduleState;
    auto* result = new (std::nothrow) NativeObject{&handle, &moduleState};
    return {.kind = NativeKind::Returned, .object = result,
            .release = [](void* value) noexcept { delete static_cast<NativeObject*>(value); }};
}

constexpr NativeFunction functions[]{
    {"next", NativeOp::Function, 0, score, next},
    {"reject", NativeOp::Function, 0, score, reject, NativeConcurrency::Concurrent}
};
constexpr NativeExports game{.types = &counter, .typeCount = 1, .functions = functions, .functionCount = 2};
constexpr NativeFunction services[]{functions[0], {"counter", NativeOp::Function, 0, score, accessor}};
constexpr NativeApi service{{.functions = services, .functionCount = 2}};

}

ALPHA_MODULE const Module* alphaModule() noexcept {
    static constexpr Module module{.name = "LuaSync", .bindings = &game, .engine = &service};
    return &module;
}
