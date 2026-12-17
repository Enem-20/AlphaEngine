#pragma once

#include "Options.hpp"
#include "scenes/Rings.hpp"
#include "scenes/Crystal.hpp"
#include "scenes/Ocean.hpp"
#include <Alpha/Engine/GameLoop.hpp>
#include <iostream>

namespace Demo {
using namespace Alpha::Engine;

class Showcase {
    Runtime& game;
    const Game::Launch& launch;
    const Options& options;
    std::uint64_t centerId{};
    enum class Scene { Rings, Crystal, Ocean } scene{};
    std::optional<OceanMenu> menu;
    float waveTime{};
    unsigned width, height;

    Result<std::uint64_t> openScene() {
        if (!options.load.empty()) {
            std::uint64_t id{};
            if (auto status = game.loadGame(options.load, id); !status) return fail(status.error());
            return id;
        }
        if (options.waves) return createWaveScene(game);
        if (options.models) return createModelScene(game, options.shadows, options.luaMaterial);
        return createScene(game, launch.config, options.luaMove.value_or(Options::defaultLuaMove));
    }

    Status openWindows() {
        for (unsigned i = 1; i < options.windows; ++i) {
            auto view = game.windows().create(std::string(launch.name) + " " + std::to_string(i + 1), 480, 360);
            if (!view) return fail(view.error());
            if (scene != Scene::Rings) continue;
            const float zoom = .5f * i;
            if (auto status = view->setCamera(width * .5f - 240 / zoom, height * .5f - 180 / zoom, zoom);
                !status) return status;
        }
        return {};
    }

    Status toggle(const char* effect) {
        auto* center = game.findObject(centerId);
        auto* settings = center ? center->getComponent<GraphicsProfile>() : nullptr;
        if (!settings) return {};
        const bool enable = !settings->allowsEffect(effect);
        if (auto status = settings->setEffectEnabled(effect, enable); !status) return status;
        std::cout << effect << ": " << (enable ? "on" : "off") << std::endl;
        return {};
    }

public:
    Showcase(Runtime& game, const Game::Launch& launch, const Options& options)
        : game(game), launch(launch), options(options), width(launch.config.width), height(launch.config.height) {}

    Status start() {
        if (launch.config.headless && options.windows > 1) return fail("Multiple windows require a renderer");
        auto id = openScene();
        if (!id) return fail(id.error());
        centerId = *id;
        auto* center = game.findObject(centerId);
        if (!center) return fail("Missing center in demo save");
        auto* profile = center->getComponent<GraphicsProfile>();
        if (!profile) {
            auto added = center->addComponent<GraphicsProfile>();
            if (!added) return fail(added.error());
            profile = *added;
        }
        if (options.fxaa) {
            if (auto s = profile->setEffectEnabled("fxaa", *options.fxaa); !s) return s;
        }
        if (profile->source == wavesProfile) scene = Scene::Ocean;
        else if (center->getComponent<MeshRenderer>()) scene = Scene::Crystal;
        if (options.ui && scene != Scene::Ocean) return fail("--ui requires the ocean scene");
        if (auto status = openWindows(); !status) return status;
        if (scene != Scene::Ocean) return {};
        const auto* water = center->getComponent<Material>();
        if (!water) return fail("Missing ocean material");
        for (const auto& p : water->parameters)
            if (p.name == "time") waveTime = p.numbers[0];
        if (options.ui) {
            auto created = OceanMenu::create(game, *water);
            if (!created) return fail(created.error());
            menu.emplace(std::move(*created));
        }
        return {};
    }

    Status update(float dt) {
        if (scene == Scene::Rings) return {};
        auto* center = game.findObject(centerId);
        if (!center) return {};
        if (scene == Scene::Ocean) {
            auto* water = center->getComponent<Material>();
            if (!water) return {};
            if (menu) {
                if (auto status = menu->update(*water); !status) return status;
            }
            if (!menu || !menu->paused) waveTime += dt;
            return water->setFloat("time", waveTime);
        }
        if (center->getComponent<MeshRenderer>()) {
            auto& rotation = center->transform().rotation;
            rotation.y = std::fmod(rotation.y + dt * 32.f, 360.f);
            rotation.x = 12.f + 8.f * std::sin(rotation.y * std::numbers::pi_v<float> / 90.f);
        }
        return {};
    }

    Status controls() {
        if (launch.config.headless) return {};
        if (auto window = game.windows().focused()) {
            constexpr int keyF = 0x09, keyB = 0x05;
            if (window->isKeyPressed(keyF)) {
                if (auto status = toggle("fxaa"); !status) return status;
            }
            if (window->isKeyPressed(keyB)) {
                if (auto status = toggle("bloom"); !status) return status;
            }
        }
        if (scene != Scene::Rings) return {};
        auto main = game.windows().main();
        if (!main) return {};
        const auto w = main->width().value_or(width), h = main->height().value_or(height);
        if (w == width && h == height) return {};
        width = w;
        height = h;
        return main->setCamera((float(launch.config.width) - width) * .5f,
                               (float(launch.config.height) - height) * .5f);
    }

    Status finish(const Game::Statistics& stats) {
        if (!options.save.empty()) {
            if (menu) {
                if (auto s = menu->hud.destroy(); !s) return s;
                if (auto s = menu->panel.destroy(); !s) return s;
            }
            if (auto s = game.saveGame(options.save, centerId); !s) return s;
        }
        auto graphics = game.graphicsInfo();
        if (!graphics) return std::unexpected(std::move(graphics).error());
        std::cout << "Backend: " << backendName(graphics->backend);
        if (graphics->backend == GraphicsBackend::Vulkan) {
            std::cout << ", timeline: " << graphics->timelineSemaphore
                      << ", sync2: " << graphics->synchronization2
                      << ", peak recording workers: " << graphics->peakRecordingWorkers
                      << ", peak secondary buffers: " << graphics->peakCommandBuffers;
        }
        if (auto main = game.windows().main()) {
            std::cout << ", requested: " << main->presentMode().value_or("unknown")
                      << ", active: " << main->activePresentMode().value_or("pending")
                      << ", MSAA requested: " << launch.config.msaaSamples << "x, active: " << graphics->activeMsaaSamples << "x"
                      << ", max FPS: " << game.settings().maxFps();
            if (stats.seconds > 0) std::cout << ", FPS: " << graphics->presentedFrames / stats.seconds;
        }
        std::cout << '\n' << "Frames: " << stats.frames << ", workers: " << game.jobs().workerCount();
        if (auto* center = game.findObject(centerId)) {
            if (scene == Scene::Ocean) std::cout << ", wave time: " << waveTime;
            else std::cout << ", center rotation: " << (scene == Scene::Crystal ? center->transform().rotation.y : center->transform().rotation.z);
            if (auto* settings = center->getComponent<GraphicsProfile>())
                std::cout << ", FXAA requested: " << (settings->postProcessing && settings->allowsEffect("fxaa") ? "on" : "off");
        }
        std::cout << '\n';
        return {};
    }
};
}
