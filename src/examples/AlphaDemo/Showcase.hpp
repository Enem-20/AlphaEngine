#pragma once

#include "Options.hpp"
#include "scenes/Rings.hpp"
#include "scenes/Crystal.hpp"
#include "scenes/Ocean.hpp"
#include <Alpha/Engine/GameLoop.hpp>
#include <Alpha/Contracts/IO.hpp>
#include <variant>

namespace Demo {
using namespace Alpha::Engine;

class Showcase {
    Runtime& game;
    const Game::Launch& launch;
    const Options& options;
    std::uint64_t centerId{};
    unsigned width, height;

    struct Rings {
        static constexpr bool followsWindow = true;
        Status update(Runtime&, std::uint64_t, float) { return {}; }
        void report(GameObject& center) const {
            Alpha::IO::out() << ", center rotation: " << center.transform().rotation.z;
        }
    };
    struct Crystal {
        static constexpr bool followsWindow = false;
        Status update(Runtime& game, std::uint64_t id, float dt) {
            auto* center = game.findObject(id);
            if (center && center->getComponent<MeshRenderer>()) {
                auto& rotation = center->transform().rotation;
                rotation.y = std::fmod(rotation.y + dt * 32.f, 360.f);
                rotation.x = 12.f + 8.f * std::sin(rotation.y * std::numbers::pi_v<float> / 90.f);
            }
            return {};
        }
        void report(GameObject& center) const {
            Alpha::IO::out() << ", center rotation: " << center.transform().rotation.y;
        }
    };
    struct Ocean {
        static constexpr bool followsWindow = false;
        float time{};
        std::optional<OceanMenu> menu;
        Status start(Runtime& game, GameObject& center, bool ui) {
            const auto* water = center.getComponent<Material>();
            if (!water) return fail("Missing ocean material");
            for (const auto& p : water->parameters)
                if (p.name == "time") time = p.numbers[0];
            if (ui) {
                auto created = OceanMenu::create(game, *water);
                if (!created) return fail(created.error());
                menu.emplace(std::move(*created));
            }
            return {};
        }
        Status update(Runtime& game, std::uint64_t id, float dt) {
            auto* center = game.findObject(id);
            auto* water = center ? center->getComponent<Material>() : nullptr;
            if (!water) return {};
            if (menu) {
                if (auto status = menu->update(*water); !status) return status;
            }
            if (!menu || !menu->paused) time += dt;
            return water->setFloat("time", time);
        }
        void report(GameObject&) const { Alpha::IO::out() << ", wave time: " << time; }
    };
    std::variant<Rings, Crystal, Ocean> scene;
    bool followsWindow() const {
        return std::visit([](const auto& active) { return active.followsWindow; }, scene);
    }

    Result<std::uint64_t> openScene() {
        if (!options.load.empty()) {
            std::uint64_t id{};
            if (auto status = game.loadGame(options.load, id); !status) return fail(status.error());
            auto* center = game.findObject(id);
            if (!center) return fail("Missing center in demo save");
            auto* profile = center->getComponent<GraphicsProfile>();
            if (profile && profile->source == wavesProfile) scene.emplace<Ocean>();
            else if (center->getComponent<MeshRenderer>()) scene.emplace<Crystal>();
            else scene.emplace<Rings>();
            return id;
        }
        if (options.waves) {
            scene.emplace<Ocean>();
            return createWaveScene(game);
        }
        if (options.models) {
            scene.emplace<Crystal>();
            return createModelScene(game, options.shadows, options.luaMaterial);
        }
        scene.emplace<Rings>();
        return createScene(game, launch.config, options.luaMove.value_or(Options::defaultLuaMove));
    }

    Status openWindows() {
        for (unsigned i = 1; i < options.windows; ++i) {
            auto view = game.windows().create(std::string(launch.name) + " " + std::to_string(i + 1), 480, 360);
            if (!view) return fail(view.error());
            if (!followsWindow()) continue;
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
        Alpha::IO::out() << effect << ": " << (enable ? "on" : "off") << Alpha::IO::endl;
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
        auto* ocean = std::get_if<Ocean>(&scene);
        if (options.ui && !ocean) return fail("--ui requires the ocean scene");
        if (auto status = openWindows(); !status) return status;
        return ocean ? ocean->start(game, *center, options.ui) : Status{};
    }

    Status update(float dt) {
        return std::visit([&](auto& active) { return active.update(game, centerId, dt); }, scene);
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
        if (!followsWindow()) return {};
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
            if (auto* ocean = std::get_if<Ocean>(&scene); ocean && ocean->menu) {
                auto& menu = ocean->menu;
                if (auto s = menu->hud.destroy(); !s) return s;
                if (auto s = menu->panel.destroy(); !s) return s;
            }
            if (auto s = game.saveGame(options.save, centerId); !s) return s;
        }
        auto graphics = game.graphicsInfo();
        if (!graphics) return std::unexpected(std::move(graphics).error());
        Alpha::IO::out() << "Backend: " << backendName(graphics->backend);
        if (graphics->backend == GraphicsBackend::Vulkan) {
            Alpha::IO::out() << ", timeline: " << graphics->timelineSemaphore
                      << ", sync2: " << graphics->synchronization2
                      << ", peak recording workers: " << graphics->peakRecordingWorkers
                      << ", peak secondary buffers: " << graphics->peakCommandBuffers;
        }
        if (auto main = game.windows().main()) {
            Alpha::IO::out() << ", requested: " << main->presentMode().value_or("unknown")
                      << ", active: " << main->activePresentMode().value_or("pending")
                      << ", MSAA requested: " << launch.config.msaaSamples << "x, active: " << graphics->activeMsaaSamples << "x"
                      << ", max FPS: " << game.settings().maxFps();
            if (stats.seconds > 0) Alpha::IO::out() << ", FPS: " << graphics->presentedFrames / stats.seconds;
        }
        Alpha::IO::out() << '\n' << "Frames: " << stats.frames << ", workers: " << game.jobs().workerCount();
        if (auto* center = game.findObject(centerId)) {
            std::visit([&](const auto& active) { active.report(*center); }, scene);
            if (auto* settings = center->getComponent<GraphicsProfile>())
                Alpha::IO::out() << ", FXAA requested: " << (settings->postProcessing && settings->allowsEffect("fxaa") ? "on" : "off");
        }
        Alpha::IO::out() << '\n';
        return {};
    }
};
}
