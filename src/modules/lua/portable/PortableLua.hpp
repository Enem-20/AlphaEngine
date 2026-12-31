#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/Transform.hpp>
#include <Alpha/Contracts/Event.hpp>
#include <cstddef>

struct lua_State;

namespace Alpha::Engine {

template<bool Reading> class FixedArchive;
struct Material;

class PortableLua {
    struct Block;
    Block* first_{};
    lua_State* vm_{};
    unsigned used_{};
    bool awake_{}, enabled_{}, started_{};
    char error_[160]{};
#if !defined(ALPHA_PS1)
    friend class GameLua;
    // Only GameLua's compile-time source entry can bypass the instruction
    // budget. Compiled traces cannot be interrupted by the count hook.
    bool trusted_{};
    [[nodiscard]] Status openTrusted(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target);
#endif

    static void* allocate(void*, void*, std::size_t, std::size_t);
    static int prepare(lua_State*);
    void resetBudget();
    [[nodiscard]] Status event(Event, float dt = 0);
    [[nodiscard]] Status failure();
    template<bool KeepDefaults = false>
    [[nodiscard]] Status readTable(FixedArchive<true>&, bool complete);
    [[nodiscard]] Status writeTable(FixedArchive<false>&);
    void release();

public:
    struct SourcePath {
#if !defined(ALPHA_PS1)
        const char* directory{};
        const char* file{};
#endif
    };
    struct Bindings {
        void* object;
        bool (*field)(void*, const char*, const char*, double&, bool, bool*);
        unsigned id;
        bool (*text)(void*, const char*, const char*, const char*&, std::size_t&, bool){};
        Material* (*material)(void*){};
    };
    struct Widgets {
        void* context;
        const char* (*type)(unsigned);
        unsigned (*create)(void*);
        bool (*destroy)(void*, unsigned);
        bool (*component)(void*, unsigned, const char*, bool);
        bool (*field)(void*, unsigned, const char*, const char*, double&, bool, bool*, const char**, std::size_t*);
    };
    struct WidgetLinks {
        unsigned (*find)(void*, const char*, const char*);
        bool (*name)(void*, unsigned, const char*);
        bool (*publish)(void*, const char*);
        bool (*attach)(void*, unsigned, unsigned);
    };
#if !defined(ALPHA_PS1)
    [[nodiscard]] static Status checkSyntax(const char* source, std::size_t size);
#endif
    PortableLua() = default;
    PortableLua(const PortableLua&) = delete;
    PortableLua& operator=(const PortableLua&) = delete;
    ~PortableLua();

    [[nodiscard]] Status open(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target,
                              const Bindings* deferred = nullptr);
    [[nodiscard]] Status open(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target,
                              const Bindings* deferred, const Widgets* widgets);
    [[nodiscard]] Status open(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target,
                              const Bindings* deferred, const Widgets* widgets, const WidgetLinks* links);
    struct LiveState {
        const void* bytes{};
        unsigned size{};
    };
#if !defined(ALPHA_PS1)
    [[nodiscard]] Status mergeLiveState(const LiveState&);
    [[nodiscard]] Status open(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target,
                              const Bindings* deferred, const Widgets* widgets, const WidgetLinks* links, SourcePath path);
    [[nodiscard]] Status open(void* memory, unsigned capacity, const char* source, unsigned size, Transform& target,
                              const Bindings* deferred, const Widgets* widgets, const WidgetLinks* links, SourcePath path,
                              const LiveState* live);
#endif
    [[nodiscard]] Status setEnabled(bool enabled);
    [[nodiscard]] Status update(float dt);
    [[nodiscard]] Result<float> invoke(const char* name, const float* args, unsigned count);
    [[nodiscard]] Result<unsigned> saveState(void* bytes, unsigned capacity);
    [[nodiscard]] Status loadState(const void* bytes, unsigned size);
    [[nodiscard]] Status write(FixedArchive<false>&);
    [[nodiscard]] Status read(FixedArchive<true>&);
    [[nodiscard]] bool awake() const noexcept { return awake_; }
    [[nodiscard]] Status resumeRegion(FixedArchive<true>& in) {
        auto status = read(in);
        if (status) enabled_ = false; // OnEnable is due on the next enabled tick.
        return status;
    }
    [[nodiscard]] static Status verify(FixedArchive<true>&);
    [[nodiscard]] Status close();
    [[nodiscard]] bool active() const noexcept { return vm_ != nullptr; }
    [[nodiscard]] unsigned used() const noexcept { return used_; }
};

}
