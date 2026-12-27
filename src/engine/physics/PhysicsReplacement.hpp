#pragma once

#include <Alpha/Engine/detail/GameArenas.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/ScenePhysics.hpp>
#include <utility>
#if ALPHA_PS1
#include <cstring>
#endif

namespace Alpha::Engine::Physics {
class PhysicsReplacement {
    ScenePhysics& live_;
    bool pending_{};
#if ALPHA_PS1
    static_assert(std::is_trivially_copyable_v<ScenePhysics>);
    void* previous_{};
#else
    ScenePhysics replacement_;
#endif

  public:
    explicit PhysicsReplacement(ScenePhysics& live) : live_(live) {}
    PhysicsReplacement(const PhysicsReplacement&) = delete;
    PhysicsReplacement& operator=(const PhysicsReplacement&) = delete;
    ~PhysicsReplacement() { rollback(); }

    Status stage(unsigned flat, unsigned solid, [[maybe_unused]] bool retain, auto&& populate) {
        if (pending_) return fail("Physics replacement already pending");
#if ALPHA_PS1
        auto& target = live_;
#else
        auto& target = replacement_;
        target.reset();
        target.inheritSettings(live_);
#endif
        if (!target.reserveReplacement(flat, solid)) return fail("Physics body storage exhausted");
#if ALPHA_PS1
        if (retain) {
            previous_ = detail::sceneArena().allocate(sizeof(live_));
            if (!previous_) return fail("Insufficient memory for physics transition");
            std::memcpy(previous_, &live_, sizeof(live_));
        }
        pending_ = true;
        target.reset();
        auto result = populate(target);
        if (!result) rollback();
        return result;
#else
        if (auto result = populate(target); !result) return result;
        std::swap(live_, replacement_);
        pending_ = true;
        return {};
#endif
    }

    void commit() {
        pending_ = false;
#if ALPHA_PS1
        detail::sceneArena().release(previous_);
        previous_ = nullptr;
#endif
    }

    void rollback() {
        if (!pending_) return;
#if ALPHA_PS1
        if (previous_) std::memcpy(&live_, previous_, sizeof(live_));
        else live_.reset();
#else
        std::swap(live_, replacement_);
#endif
        commit();
    }
};
}
