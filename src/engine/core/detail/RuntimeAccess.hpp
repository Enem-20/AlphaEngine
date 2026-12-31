#pragma once

#include <Alpha/Contracts/Result.hpp>
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
#include <atomic>
#include <thread>
#endif

namespace Alpha::Engine::detail {

// A packed scene and the host presenting it share one operation boundary.
// Check the immutable thread ID before reading any owner-only state.
class RuntimeAccess {
    static constexpr auto wrongThread = "Operation requires the owning thread";
#if !ALPHA_PS1 && !ALPHA_MEGADRIVE
    const std::thread::id owner_ = std::this_thread::get_id();
    std::atomic_bool stopped_{};
#else
    bool stopped_{};
#endif
    bool ticking_{}, changingModule_{}, activating_{};
    const char* exclusive_{};

public:
    [[nodiscard]] bool onOwner() const noexcept {
#if ALPHA_PS1 || ALPHA_MEGADRIVE
        return true;
#else
        return owner_ == std::this_thread::get_id();
#endif
    }
    [[nodiscard]] Status checkThread() const {
        if (!onOwner()) return fail(wrongThread);
        return {};
    }
    [[nodiscard]] const char* ownerError() const noexcept {
        if (!onOwner()) return wrongThread;
        if (stopped_) return "Runtime is shut down";
        if (changingModule_) return "Module operation in progress";
        return exclusive_;
    }
    [[nodiscard]] Status requireOwner() const {
        if (auto error = ownerError()) return fail(error);
        return {};
    }
    [[nodiscard]] Status requireIdle() const {
        if (auto status = requireOwner(); !status) return status;
        if (activating_) return fail("Scene activation in progress");
        if (ticking_) return fail("Operation requires a gap between ticks");
        return {};
    }
    [[nodiscard]] bool stopped() const noexcept { return stopped_; }

    template<class F> [[nodiscard]] Status frame(F&& run) {
        if (auto status = requireIdle(); !status) return status;
        ticking_ = true;
        struct Reset {
            bool& flag;
            ~Reset() { flag = false; }
        } reset{ticking_};
        return run();
    }

    // Callbacks may re-enter the public API during a multi-step operation.
    // Worker-side settings validation is serialized by SettingsState.
    struct Activation {
        RuntimeAccess& access;
        bool previous;
        explicit Activation(RuntimeAccess& state) : access(state), previous(state.activating_) { access.activating_ = true; }
        ~Activation() { access.activating_ = previous; }
        Activation(const Activation&) = delete;
    };

    struct Exclusive {
        RuntimeAccess* owner;
        const char* previous;
        Exclusive(RuntimeAccess& state, const char* reason)
            : owner(state.onOwner() ? &state : nullptr), previous(owner ? owner->exclusive_ : nullptr) {
            if (owner) owner->exclusive_ = reason;
        }
        ~Exclusive() { if (owner) owner->exclusive_ = previous; }
        Exclusive(const Exclusive&) = delete;
    };

    // Automatic reload may run at the host's frame boundary. Public module
    // edits additionally require an idle frame in ModuleService.
    struct ModuleChange {
        RuntimeAccess& access;
        explicit ModuleChange(RuntimeAccess& state) : access(state) { access.changingModule_ = true; }
        ~ModuleChange() { access.changingModule_ = false; }
        ModuleChange(const ModuleChange&) = delete;
    };

    template<class F> [[nodiscard]] Status shutdown(F&& close) {
        if (auto status = checkThread(); !status) return status;
        if (stopped_) return {};
        if (auto status = requireIdle(); !status) return status;
        stopped_ = true;
        return close();
    }
};

// Invoked after draining jobs and before unloading any scene dependencies.
struct SceneCleanup {
    void* context{};
    Status (*close)(void*){};
    [[nodiscard]] Status operator()() const { return close ? close(context) : Status{}; }
};

}
