#pragma once

#include <Alpha/Engine/GameDevice.hpp>
#include <Alpha/Engine/GameFiles.hpp>
#include <Alpha/Engine/GameFrame.hpp>
#include <Alpha/Engine/RuntimeResources.hpp>
#include <Alpha/Engine/detail/SceneMaterials.hpp>
#include <Alpha/Engine/GameUI.hpp>
#include <Alpha/Engine/detail/SceneObjects.hpp>
#include <Alpha/Engine/detail/ObjectCreations.hpp>
#include <Alpha/Engine/detail/SceneBehaviours.hpp>
#include <Alpha/Engine/detail/FrameLayers.hpp>
#include <Alpha/Engine/detail/SessionStorage.hpp>
#include <Alpha/Engine/SaveExtension.hpp>
#if !ALPHA_PS1
#include <cstdio>
#include <memory>
#endif

namespace Alpha::Engine::detail {

// Objects and their Lua bindings must move together. Their addresses remain
// stable when a fully decoded scene replaces the active one.
struct SessionScene {
    SessionStorage<SceneObjects> objects;
    SceneBehaviours behaviours;
    SessionStorage<UI::SceneUI> ui;
    [[no_unique_address]] RectangleCache rectangles;
};

struct GameSession {
    ObjectCreations<unsigned, GameLimits::dynamic ? 0 : GameLimits::objects> creations;
    GameDevice device;
#if ALPHA_PS1
    SessionScene fixed;
    SessionScene* active = &fixed;
#else
    std::unique_ptr<SessionScene> active{new (std::nothrow) SessionScene};
#endif
    void (*onCleanupError)(const Status&) noexcept{};
    SessionStorage<SceneResources> resources;
    FrameLayers<RuntimeResources> layers;
    unsigned width{}, height{};
    unsigned long long sceneRevision{};
#if !ALPHA_PS1 || ALPHA_SCENE_WORLD || ALPHA_GAME_WORLDS
    SaveConnection saveExtension;
#endif
    Status (*drawScene)(GameSession&, RuntimeResources&){};

    RuntimeAccess& access() noexcept { return device.access(); }

    SceneObjects& bind(SessionScene& state) {
        auto& world = state.objects.get();
        world.setAccess(access(), onCleanupError);
        world.setHost({width, height, "", &device, &resources.get()});
        world.attach(state.behaviours.host());
        return world;
    }

    SceneObjects& scene() {
        if (!drawScene) {
            bind(*active);
            drawScene = [](GameSession& s, RuntimeResources& assets) -> Status {
                auto& world = *s.active->objects.value;
                auto features = s.device.capabilities();
                if (!features) return fail(features.error());
                auto* meshes = SceneGeometry::present(world, features->nativeGeometry) ? &s.layers.meshes() : nullptr;
                return s.device.drawScene(s.layers.frame, s.width, s.height, [&] {
#if ALPHA_PS1 && ALPHA_SCENE_MIXED
                    auto& frame = s.layers.frame;
                    const auto first = frame.commandCount();
                    auto width = s.width, height = s.height;
                    const auto& camera = s.device.camera_;
                    if (meshes && camera != Camera2D{}) {
                        auto extent = [&](unsigned pixels, float origin) {
                            float value = pixels / camera.zoom + 2 * origin;
                            return value >= 1 && value <= 32767 ? unsigned(value + .5f) : pixels;
                        };
                        width = extent(width, camera.x);
                        height = extent(height, camera.y);
                    }
                    auto result = renderScene(world, frame, assets, meshes, width, height,
                                              features->nativeGeometry, &s.active->rectangles);
                    if (result) frame.finishScene(first);
                    return result;
#else
                    return renderScene(world, s.layers.frame, assets, meshes, s.width, s.height,
                                       features->nativeGeometry, &s.active->rectangles);
#endif
                });
            };
        }
        return *active->objects.value;
    }

    [[nodiscard]] Status stop() {
        return device.shutdown({this, [](void* context) -> Status {
            auto& session = *static_cast<GameSession*>(context);
            session.resources.get().close();
            auto scripts = session.active->behaviours.close();
            auto* world = session.active->objects.value;
            auto status = world ? world->shutdown() : Status{};
            return scripts ? status : scripts;
        }});
    }

    ~GameSession() { (void)stop(); }

    [[nodiscard]] Status present(GameInput keys, float dt, const RenderFrame* extra) {
        auto& frame = layers.frame;
        RuntimeResources assets{resources.get(), device.jobs()};
        if (auto status = layers.refresh(assets); !status) return status;
        if (drawScene) {
            if (auto status = drawScene(*this, assets); !status) return status;
        }
        if (auto status = layers.appendOverlay(); !status) return status;
        if (active->objects.value) {
            auto status = active->ui.get().frame(*active->objects.value, width, height, keys, frame, assets);
            if (!status) return status;
        }
        if (auto status = layers.paint(width, height, keys); !status) return status;
        if (extra) {
            if (auto status = frame.append(*extra); !status) return status;
        }
        return device.present(dt, frame.frame(extra ? extra->window : 0));
    }

    [[nodiscard]] Status advanceScripts(float dt, GameInput keys) {
        if (!drawScene) return {};
        auto& world = *active->objects.value;
        if (auto status = world.tick(dt, keys, device.jobs()); !status) return status;
        return active->behaviours.tick(dt, world, device.jobs());
    }

    template<class F> [[nodiscard]] Status tick(float dt, bool simulate, F&& afterUpdate, const RenderFrame* extra = nullptr) {
        return access().frame([&] { return runFrame(dt, simulate, afterUpdate, extra); });
    }

private:
    template<class F> Status runFrame(float dt, bool simulate, F& afterUpdate, const RenderFrame* extra) {
        if (auto status = GameFrame::validateTick(dt, extra, &layers.frame, device.windows()); !status) return status;
        struct Reset {
            GameSession& s;
            ~Reset() { s.layers.reset(); }
        } reset{*this};
        const auto keys = device.input();
        if (simulate) {
            if (auto status = advanceScripts(dt, keys); !status) return status;
        }
        if (auto status = invokeChecked(afterUpdate); !status) return status;
        return present(keys, dt, extra);
    }
};
}
