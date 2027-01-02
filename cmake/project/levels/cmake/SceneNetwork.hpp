#pragma once

#include "Geometry.hpp"
#include "ReplicaLayout.hpp"
#include <Alpha/Engine/ScenePrediction.hpp>
#include <Alpha/Engine/SceneReplication.hpp>
#include <Alpha/Engine/SceneSession.hpp>
#include <optional>
#include <span>

namespace Gameplay::Layout {
struct PredictionSettings {
    unsigned schema{};
    Net::PredictionStep step{};
#if ALPHA_PLAY_MODULE
    bool host{};
#endif
};
// Lives inside the scene instance so a failed activation drops both the
// candidate bindings and its transport, leaving the previous instance intact.
class SceneNetwork {
    using Id = decltype(std::declval<GameObject&>().id());
    Net::SceneReplication plan_;
    Net::ScenePrediction prediction_;
    Net::SceneSession session_;
    bool client_{};

public:
    Status prepare(Runtime&, const Level&, std::span<const Id>, const SceneNetwork& previous,
                   const std::optional<NetworkSession>& settingsOverride, const Net::SceneCredentials*,
                   const ReplicaLayout&, PredictionSettings);
    Status restore(Runtime& runtime, std::span<const Id> restored, auto hooks) {
        for (const auto id : restored) {
            auto* object = runtime.findObject(id);
            if (object && object->getComponent<Net::NetworkReplica>())
                if (auto s = plan_.bindReplica(*object); !s) return s;
        }
        if (auto s = plan_.finishRestore(runtime, hooks); !s) return s;
        return prediction_.sync(plan_);
    }
    const Net::SceneSession& session() const { return session_; }
    Result<GameObject*> spawn(Runtime& runtime, unsigned prefabId, auto hooks) {
        if (client_) return fail("Only the server can spawn replicas");
        return plan_.spawn(runtime, prefabId, hooks);
    }
    Status despawn(Runtime& runtime, unsigned networkId, auto hooks) {
        if (client_) return fail("Only the server can remove replicas");
        return plan_.despawn(runtime, networkId, hooks);
    }
    GameObject* find(Runtime& runtime, unsigned networkId) { return plan_.find(runtime, networkId); }
    GameObject* find(Runtime& runtime, unsigned memberId, unsigned templateId) {
        return plan_.find(runtime, memberId, templateId);
    }
    Status input(Vec3 axes) {
#if ALPHA_PLAY_MODULE
        if (session_.hosting()) return prediction_.hostInput(axes);
#endif
        if (!client_) return fail("Network input requires a client session");
        return prediction_.input(axes);
    }
    Status input(unsigned networkId, Vec3 axes) {
        if (!client_) return fail("Network input requires a client session");
        return prediction_.input(networkId, axes);
    }
    Status update(Runtime& runtime, auto hooks) {
        if (auto s = prediction_.sync(plan_); !s) return s;
        auto status = session_.tick(runtime,
            [&](std::span<unsigned char> bytes) {
                hooks.sync(false);
                return plan_.capture(runtime, bytes);
            },
            [&](std::span<const unsigned char> bytes) -> Result<bool> {
                auto applied = plan_.receive(runtime, bytes, hooks);
                if (applied && *applied) {
                    hooks.sync(true);
                    if (auto s = prediction_.sync(plan_); !s) return fail(s.error());
                }
                return applied;
            },
            prediction_);
        // Prediction/reconciliation may have advanced a parent once more.
        hooks.sync(false);
        return status;
    }
};
}
