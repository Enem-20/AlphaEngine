#pragma once

#include <Alpha/Engine/GameDevice.hpp>
#include <Alpha/Engine/GameFiles.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/RuntimeResources.hpp>
#include <Alpha/Engine/detail/SceneMaterials.hpp>
#include <Alpha/Engine/GameUI.hpp>
#include <Alpha/Engine/detail/SceneObjects.hpp>
#include <Alpha/Engine/detail/SceneBehaviours.hpp>
#include <Alpha/Engine/detail/FrameLayers.hpp>

namespace Alpha::Engine::detail {

struct GameSession {
    GameDevice device;
    SessionStorage<SceneObjects> objects;
    SceneBehaviours behaviours;
    SessionStorage<SceneResources> resources;
    FrameLayers<RuntimeResources> layers;
    SessionStorage<UI::SceneUI> sceneUI;
    unsigned width{}, height{};
    bool ticking{}, stopped{}, nativeGeometry{};
    Status (*drawScene)(GameSession&){};

    SceneObjects& scene() {
        auto& world = objects.get();
        if (!drawScene) {
            world.setHost({width, height, "", &device, &resources.get()});
            world.attach(behaviours.host());
            drawScene = [](GameSession& s) -> Status {
                auto& world = *s.objects.value;
                RuntimeResources assets{s.resources.get(), s.device.jobs()};
                auto* meshes = world.hasMeshes() ? &s.layers.meshes() : nullptr;
#if ALPHA_PS1
                if (s.device.camera_ == Camera2D{}) s.layers.frame.clip(s.width, s.height);
#endif
                auto status = renderScene(world, s.layers.frame, assets, meshes, s.width, s.height, s.nativeGeometry);
#if ALPHA_PS1
                s.layers.frame.clip(0, 0);
#endif
                return status;
            };
        }
        return world;
    }

    [[nodiscard]] Status stop() {
        if (stopped) return {};
        if (ticking) return fail("Cannot shut down during a tick");
        stopped = true;
        auto scripts = behaviours.close();
        auto status = objects.value ? objects.value->shutdown() : Status{};
        return scripts ? status : scripts;
    }

#if ALPHA_PS1
    inline static bool inUse{};
#endif
    static GameSession* allocate() {
#if ALPHA_PS1
        if (inUse) return nullptr;
        alignas(GameSession) static unsigned char storage[sizeof(GameSession)];
        inUse = true;
        return ::new (storage) GameSession;
#else
        return new (std::nothrow) GameSession;
#endif
    }

    void release() {
        (void)stop();
#if ALPHA_PS1
        this->~GameSession();
        inUse = false;
#else
        delete this;
#endif
    }

    [[nodiscard]] Status present(GameInput keys, float dt, const RenderFrame* extra) {
        auto& frame = layers.frame;
        if (auto status = layers.refresh(RuntimeResources{resources.get(), device.jobs()}); !status) return status;
        if (drawScene) {
            if (auto status = drawScene(*this); !status) return status;
        }
        if (auto status = layers.appendOverlay(); !status) return status;
        if (objects.value) {
            auto status = sceneUI.get().frame(*objects.value, width, height, keys, frame,
                                              RuntimeResources{resources.get(), device.jobs()});
            if (!status) return status;
        }
        if (auto status = layers.paint(width, height, keys); !status) return status;
        if (extra) {
            if (auto status = frame.append(*extra); !status) return status;
        }
        return device.tick(dt, frame.frame(extra ? extra->window : 0));
    }

    template<class F> [[nodiscard]] Status tick(float dt, bool simulate, F&& afterUpdate, const RenderFrame* extra = nullptr) {
        if (stopped || ticking || !(dt >= 0.f && dt <= 3.4e38f)) return fail("Invalid runtime tick");
        if (extra && layers.frame.aliases(*extra)) return fail("Cannot submit the current draw buffer twice");
        ticking = true;
        struct Reset {
            GameSession& s;
            ~Reset() {
                s.ticking = false;
                s.layers.reset();
            }
        } reset{*this};
        const auto keys = device.input();
        if (simulate && drawScene) {
            auto& world = *objects.value;
            if (auto status = world.tick(dt, keys, device.jobs()); !status) return status;
            if (auto status = behaviours.tick(dt, world, device.jobs()); !status) return status;
        }
        if (auto status = invokeChecked(afterUpdate); !status) return status;
        return present(keys, dt, extra);
    }
};
}
