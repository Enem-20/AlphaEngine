#pragma once
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/MegaDrive.hpp>

namespace Alpha::Engine {
// Four named slots. Each keeps the previous valid copy until the new record
// passes readback. Scratch is shared between operations, never on the stack.
namespace detail { template<class> class CartridgeArchive; }
class GameSlot {
    template<class> friend class detail::CartridgeArchive;
    using Byte = MegaDrive::Byte;
    static inline volatile Byte* memory_{};
    static inline unsigned stride_{};
    static inline bool busy_{};
    struct Lock {
        Lock() { busy_ = true; }
        ~Lock() { busy_ = false; }
    };
    static Status store(const char*, const Byte*, unsigned);
    static Result<unsigned> fetch(const char*, Byte*);
    static Byte* scratch();
public:
    static constexpr unsigned capacity = 4096 - 32;
    static constexpr unsigned storageSize = 32768;
    static void mount(volatile Byte* memory, unsigned stride = 1) {
        memory_ = memory;
        stride_ = stride;
    }
    static bool available() { return memory_ != nullptr; }
    template<class F> static Status encode(const char* name, F&& write) {
        if (!memory_ || busy_) return fail("Save storage unavailable");
        Lock lock;
        auto size = write(scratch(), capacity);
        if (!size) return fail(size.error());
        return store(name, scratch(), *size);
    }
    template<class F> static Status decode(const char* name, F&& read) {
        if (!memory_ || busy_) return fail("Save storage unavailable");
        Lock lock;
        auto size = fetch(name, scratch());
        if (!size) return fail(size.error());
        return read(scratch(), *size);
    }
};
}
