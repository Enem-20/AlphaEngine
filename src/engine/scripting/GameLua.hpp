#pragma once

#include <Alpha/Engine/GameLimits.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/Transform.hpp>
#include <cstring>
#include <type_traits>
#if defined(ALPHA_PORTABLE_LUA) && ALPHA_PORTABLE_LUA
#include <Alpha/Engine/PortableLua.hpp>
#if !ALPHA_PS1
#if defined(ALPHA_ANDROID_LUAJIT) && defined(__aarch64__)
#include <sys/mman.h>
#else
#include <memory>
#include <new>
#endif
#endif
#endif

namespace Alpha::Engine {

namespace detail { class SceneBehaviours; }

#if defined(ALPHA_PORTABLE_LUA) && ALPHA_PORTABLE_LUA
namespace detail {
template<unsigned Bytes>
struct LuaStorage {
    alignas(16) unsigned char bytes[Bytes];
    void* acquire(unsigned size) noexcept { return size <= Bytes ? bytes : nullptr; }
    void release() noexcept {}
};

#if !ALPHA_PS1
template<>
struct LuaStorage<0> {
#if defined(ALPHA_ANDROID_LUAJIT) && defined(__aarch64__)
    // Android heap pointers can be tagged. LuaJIT GC64 requires untagged
    // addresses. Allocate pages directly without changing process policy.
    void* memory{};
    unsigned length{};
    LuaStorage() = default;
    LuaStorage(const LuaStorage&) = delete;
    LuaStorage& operator=(const LuaStorage&) = delete;
    ~LuaStorage() { release(); }
    void* acquire(unsigned size) noexcept {
        auto* pages = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (pages == MAP_FAILED) return nullptr;
        length = size;
        return memory = pages;
    }
    void release() noexcept {
        if (memory) munmap(memory, length);
        memory = nullptr;
    }
#else
    std::unique_ptr<unsigned char[]> memory;
    void* acquire(unsigned size) noexcept {
        memory.reset(new (std::nothrow) unsigned char[size]);
        return memory.get();
    }
    void release() noexcept { memory.reset(); }
#endif
};
#endif
}
#endif

class GameLua {
    friend class detail::SceneBehaviours;
public:
    GameLua() = default;
    GameLua(const GameLua&) = delete;
    GameLua& operator=(const GameLua&) = delete;

    template<unsigned Bytes>
    struct State {
        static_assert(Bytes > 0);
        unsigned size{};
        unsigned char bytes[Bytes]{};
    };

#if defined(ALPHA_PORTABLE_LUA) && ALPHA_PORTABLE_LUA
private:
    detail::LuaStorage<GameLimits::dynamic ? 0 : GameLimits::luaBytes> memory_;
    PortableLua script_;

    [[nodiscard]] Status start(const char* source, unsigned size, Transform& target, const PortableLua::Bindings* bindings,
                               [[maybe_unused]] PortableLua::SourcePath path = {},
                               const PortableLua::Widgets* widgets = nullptr, unsigned screenBytes = 256 * 1024,
                               const PortableLua::WidgetLinks* links = nullptr,
                               [[maybe_unused]] const PortableLua::LiveState* checkpoint = nullptr) {
        if (active()) return fail("Lua state already open");
        if (!source || !size) return fail("Expected Lua source");
        const auto bytes = widgets && GameLimits::dynamic && capacity() < screenBytes ? screenBytes : capacity();
        auto* memory = memory_.acquire(bytes);
        if (!memory) return fail("Cannot allocate Lua memory");
#if ALPHA_PS1
        auto status = script_.open(memory, bytes, source, size, target, bindings, widgets, links);
#elif ALPHA_PLAY_MODULE
        auto status = script_.open(memory, bytes, source, size, target, bindings, widgets, links, path, checkpoint);
#else
        auto status = script_.open(memory, bytes, source, size, target, bindings, widgets, links, path);
#endif
        if (!status) memory_.release();
        return status;
    }

public:
    [[nodiscard]] static constexpr bool available() noexcept { return true; }
    [[nodiscard]] static constexpr unsigned capacity() noexcept { return GameLimits::luaBytes; }
    [[nodiscard]] bool active() const noexcept { return script_.active(); }
    [[nodiscard]] unsigned used() const noexcept { return script_.used(); }

    [[nodiscard]] Status open(const char* source, unsigned size, Transform& target) {
        return start(source, size, target, nullptr);
    }

    // Only for trusted code embedded in the executable, never external files.
    template<auto& Source>
        requires (std::is_bounded_array_v<std::remove_reference_t<decltype(Source)>> &&
                  std::is_same_v<decltype(Source[0]), const char&>)
    [[nodiscard]] Status openEmbedded(Transform& target) {
        static_assert(sizeof(Source) <= ~0u);
        constexpr unsigned size = sizeof(Source) - (Source[sizeof(Source) - 1] == '\0');
#if !ALPHA_PS1
        if (active()) return fail("Lua state already open");
        constexpr unsigned bytes = capacity();
        auto* memory = memory_.acquire(bytes);
        if (!memory) return fail("Cannot allocate Lua memory");
        auto status = script_.openTrusted(memory, bytes, Source, size, target);
        if (!status) memory_.release();
        return status;
#else
        return open(Source, size, target);
#endif
    }

    [[nodiscard]] Status open(const char* source, unsigned size, Transform& target, const PortableLua::Widgets& widgets,
                              unsigned screenBytes = 256 * 1024, const PortableLua::WidgetLinks* links = nullptr,
                              PortableLua::SourcePath path = {}, const PortableLua::LiveState* checkpoint = nullptr) {
        return start(source, size, target, nullptr, path, &widgets, screenBytes, links, checkpoint);
    }

    [[nodiscard]] Status update(float dt) { return script_.update(dt); }
    [[nodiscard]] Result<float> invoke(const char* name, const float* args, unsigned count) {
        return script_.invoke(name, args, count);
    }
    [[nodiscard]] Status close() {
        auto status = script_.close();
        memory_.release();
        return status;
    }

    [[nodiscard]] Result<unsigned> saveState(void* bytes, unsigned capacity) {
        return script_.saveState(bytes, capacity);
    }

    [[nodiscard]] Status loadState(const void* bytes, unsigned size) {
        return script_.loadState(bytes, size);
    }
#if ALPHA_PLAY_MODULE && !ALPHA_PS1
    [[nodiscard]] Status mergeLiveState(const PortableLua::LiveState& live) {
        return script_.mergeLiveState(live);
    }
#endif
#else
private:
    static constexpr auto disabled = "Lua is disabled in this build";

public:
    [[nodiscard]] static constexpr bool available() noexcept { return false; }
    [[nodiscard]] static constexpr unsigned capacity() noexcept { return 0; }
    [[nodiscard]] bool active() const noexcept { return false; }
    [[nodiscard]] unsigned used() const noexcept { return 0; }
    [[nodiscard]] Status open(const char*, unsigned, Transform&) { return fail(disabled); }
    [[nodiscard]] Status update(float) { return fail(disabled); }
    [[nodiscard]] Result<float> invoke(const char*, const float*, unsigned) { return fail(disabled); }
    [[nodiscard]] Status close() { return fail(disabled); }
    [[nodiscard]] Result<unsigned> saveState(void*, unsigned) { return fail(disabled); }
    [[nodiscard]] Status loadState(const void*, unsigned) { return fail(disabled); }
#endif

    [[nodiscard]] Status open(const char* source, Transform& target) {
        if constexpr (!available()) return open(source, 0, target);
        const auto size = source ? std::strlen(source) : 0;
        if (size > ~0u) return fail("Lua source too large");
        return open(source, static_cast<unsigned>(size), target);
    }

    template<unsigned Bytes>
    [[nodiscard]] Status saveState(State<Bytes>& state) {
        auto saved = saveState(state.bytes, Bytes);
        if (!saved) return fail(saved.error());
        state.size = *saved;
        std::memset(state.bytes + state.size, 0, Bytes - state.size);
        return {};
    }

    template<unsigned Bytes>
    [[nodiscard]] Status loadState(const State<Bytes>& state) {
        if (state.size > Bytes) return fail("Lua checkpoint exceeds capacity");
        return loadState(state.bytes, state.size);
    }
};

}
