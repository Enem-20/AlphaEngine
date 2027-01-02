#include "ProjectOptions.hpp"
#include "ProjectCheck.hpp"
#include "ScreenReference.hpp"
#include "ProjectNetwork.hpp"
#include "ProjectScene.hpp"
#include <Alpha/Engine/Authoring/SceneBuild.hpp>
#include <Alpha/Engine/Authoring/SceneFiles.hpp>
#include <Alpha/Engine/Gamepad.hpp>
#include <Alpha/Engine/NetworkMonitor.hpp>
#include <Alpha/Engine/PlayerInput2D.hpp>
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/System.hpp>
#include <chrono>
#include <memory>
#include <thread>

namespace Alpha::Server {
namespace {
using namespace Engine;
using Project = Authoring::SceneProject<Authoring::LevelFormat>;
using Clock = std::chrono::steady_clock;

Status loadModules(Runtime& runtime, const std::filesystem::path& bin) {
    const auto modules = bin / "modules";
    for (auto name : {"AlphaResources", "AlphaAudio", "AlphaMaterial", "AlphaModel", "AlphaTexture",
                      "AlphaLua", "AlphaRenderer", "AlphaUI"}) {
        if (auto s = runtime.loadModule(modules / (std::string(name) + ALPHA_MULTIPLAYER_MODULE_SUFFIX)); !s)
            return s;
    }
    Alpha::IO::InputFile extra(bin.parent_path() / "editor.modules");
    for (std::string file; Alpha::IO::getline(extra, file);) {
        if (file.empty() || std::filesystem::path(file).filename() != file)
            return fail("Invalid game module filename");
        if (auto s = runtime.loadModule(modules / file); !s) return s;
    }
    return {};
}

void localViews(Project& project) {
    for (auto& scene : project.scenes) {
        int first = -1;
        bool second{};
        for (int i = 0; i < int(scene.objects.size()); ++i) {
            auto& object = scene.objects[i];
            if (Editor::NetworkAuthoring::find(object, "SplitScreen")) {
                first = -1;
                break;
            }
            const auto port = Editor::project_scene::playerPort(object);
            if (!port) first = i;
            if (port == 1) second = true;
        }
        if (first >= 0 && second) scene.objects[first].components.push_back({"SplitScreen", {}});
    }
}

struct Controls {
    Gamepad gamepad;
    Vec3 read(Runtime& runtime, unsigned frame, const ProjectOptions& options, bool automatic, bool spatial) {
        Controls2D input;
        float action{};
        if (options.headless) {
            input.direction.x = ((frame / 90 + options.settings.player) % 2) ? 1.f : -1.f;
        } else {
            if (auto window = runtime.windows().main()) {
                input.keyboard(*window);
                if (window->isKeyDown(8) || window->isKeyDown(44)) action = 1;
                else if (window->isKeyDown(42)) action = -1;
            }
            auto controller = gamepad.readPort(0);
            input.applyPad(controller.buttons, controller.stick, controller.aim);
            if (controller.buttons.held(GameButton::Cross)) action = 1;
            else if (controller.buttons.held(GameButton::Circle)) action = -1;
        }
        const auto [x, y] = input.direction;
        if (automatic) return {x, y, action};
        return spatial ? Vec3{x, 0, y} : Vec3{x, y, 0};
    }
};

Status simulate(Runtime& runtime, const ProjectOptions& options, const Editor::PlayApi& api,
                const Editor::ProjectNetwork& net, void* game, bool automatic, bool spatial) {
    std::unique_ptr<FrameProfiler> profiler;
    Editor::ProfileTimeline timeline;
    if (options.monitor || (options.ticks && !options.local()) || !options.capture.empty()) {
        profiler = std::make_unique<FrameProfiler>();
        profiler->record(true);
    }
    if (!options.local()) {
        if (auto address = net.local(game); !address) return fail(address.error());
        if (options.monitor)
            if (auto s = publish(Net::Monitor::ready); !s) return s;
    }
    Controls input;
    auto next = Clock::now();
    constexpr auto interval = std::chrono::nanoseconds(1'000'000'000 / 60);
    for (unsigned i = 0; (!options.ticks || i < options.ticks) && !runtime.shouldQuit(); ++i) {
        if (options.client() || (options.host() && !automatic))
            if (auto s = net.input(game, input.read(runtime, i, options, automatic, spatial)); !s) return s;
        auto tick = [&] { return api.frame(game, runtime, 1.f / 60); };
        auto step = [&]() -> Status {
            if (options.headless)
                return runtime.withGameView(false, false, nullptr, tick);
            if (auto w = runtime.windows().main())
                api.view(game, {0, 0, w->width().value_or(960), w->height().value_or(540)});
            return tick();
        };
        if (profiler) {
            {
                auto frame = profiler->frame(runtime);
                if (auto s = step(); !s) return s;
            }
            if (!options.capture.empty()) timeline.observe(*profiler);
            if (options.monitor && ((i + 1) % 15 == 0 || i + 1 == options.ticks)) {
                char buffer[Net::Monitor::capacity];
                if (auto s = publish(Net::Monitor::write(profiler->network(), buffer)); !s) return s;
            }
        } else if (auto s = step(); !s) return s;
        next += interval;
        const auto now = Clock::now();
        if (next + interval * 4 < now) next = now;
        std::this_thread::sleep_until(next);
    }
    if (!options.capture.empty())
        if (auto s = exportRun(runtime, options, api.scene(game), timeline, *profiler); !s) return s;
    if (!options.monitor) {
        const auto m = profiler ? profiler->network().latest() : Net::Metrics{};
        std::printf("scene=%s players=%u peers=%u tx=%u rx=%u full=%u delta=%u\n",
                    api.scene(game), options.players, m.peers, m.sentPackets, m.receivedPackets, m.fullUpdates, m.deltaUpdates);
        if (options.client() && options.ticks && !m.receivedPackets) return fail("No reply from project host");
    }
    return {};
}

Status play(const ProjectOptions& options, const Net::SceneCredentials& keys,
            const Editor::PlayApi& api, const Editor::ProjectNetwork& net) {
    const auto assets = options.root / "assets";
    const auto bin = options.module.parent_path();
    auto data = Authoring::SceneFiles::loadSnapshot<Project>(assets / "scenes.json", api.validate);
    if (!data) return fail(data.error());
    unsigned first{};
    if (!options.scene.empty())
        while (first < data->scenes.size() && data->scenes[first].name != options.scene) ++first;
    if (first == data->scenes.size()) return fail("Unknown project scene: " + std::string(options.scene));
    auto& scene = data->scenes[first];
    const bool automatic = !options.local() && Editor::automaticProjectScene(scene);
    bool spatial{};
    for (auto& object : scene.objects)
        if (object.bits("NetworkPrediction", "player", 0) == options.settings.player) spatial = object.spatial();
    {
        std::vector<Editor::ComponentSource> sources;
        if (options.players > 1)
            (api.describeReferences ? api.describeReferences : api.describe)(sources);
        if (auto s = Editor::preparePlayerSlots(*data, options.players, net.worldMembers, sources); !s) return s;
    }
    if (options.local()) {
        if (options.players > 1) localViews(*data);
    }
    else if (auto s = Editor::prepareProjectScene(*data, net.worldMembers); !s) return s;
    if (auto s = data->validate(api.validate); !s) return s;
    Authoring::SceneBuild<Authoring::LevelFormat> build;
    const auto generated = bin.parent_path() / "scene-code/import/spline-objects.json";
    if (auto s = build.prepare(*data, assets, generated, api.validate); !s) return s;

    Config config;
    config.headless = options.headless;
    config.windowTitle = options.root.filename().string() + " / " + scene.name + " / " +
                         std::string(options.mode) + " " + std::to_string(options.settings.player);
    config.width = 960;
    config.height = 540;
    config.workers = 2;
    ScreenReference screen;
    if (!options.screen.empty()) {
        if (auto s = screen.start(); !s) return s;
        config.headless = false;
        config.width = 1280;
        config.height = 800;
        config.graphics.backend = options.screenVulkan ? GraphicsBackend::Vulkan : GraphicsBackend::OpenGL33;
    }
    config.assetRoot = bin / "assets";
    auto runtime = Runtime::create(std::move(config));
    if (!runtime) return fail(runtime.error());
    runtime->networkSimulation = options.link;
    if (auto s = loadModules(*runtime, bin); !s) return s;
    auto empty = runtime->serializeGame();
    if (!empty) return fail(empty.error());
    if (auto s = runtime->beginGameScope(); !s) return s;
    auto run = [&]() -> Status {
        std::unique_ptr<void, void(*)(void*)> game{
            api.create(build.levels().data(), unsigned(build.levels().size()), first), api.destroy};
        if (!game) return fail("Cannot create project instance");
        if (auto s = net.configure(game.get(), options.settings, options.local() ? nullptr : &keys); !s)
            return s;
        const auto mode = options.local() ? options.devices : options.client() ? "client" : options.mode;
        if (!options.checking() || options.players > 1)
            if (auto s = net.devices(game.get(), mode, options.settings.player, automatic); !s) return s;
        auto result = runtime->clearLuaBehaviourSources(true);
        if (result && options.checking()) {
            result = checkProject(*runtime, options, api, game.get(), scene.name);
        } else if (result) {
            result = api.start(game.get(), *runtime);
            if (result) result = simulate(*runtime, options, api, net, game.get(), automatic, spatial);
        }
        if (result && !options.screen.empty())
            result = screen.finish(options.screen, options.takeScreen, options.tolerance);
        if (auto s = runtime->jobs().waitIdle(); !s) return s;
        if (auto s = runtime->deserializeGame(*empty); !s && result) return s;
        return result;
    };
    auto result = run();
    if (auto s = runtime->clearLuaBehaviourSources(); !s && result) result = std::move(s);
    if (auto s = runtime->endGameScope(); !s && result) result = std::move(s);
    auto stopped = runtime->shutdown();
    return result ? stopped : result;
}
}

Engine::Status runProject(int argc, char** argv) {
    ProjectOptions options;
    Engine::Net::SceneCredentials keys;
    if (auto s = options.parse(argc, argv, keys); !s) return s;
    auto library = Engine::DynamicLibrary::open(options.module);
    if (!library) return Engine::fail(library.error());
    auto entry = library->symbol("alphaPlay"), network = library->symbol("alphaProjectNetwork");
    const auto* api = entry ? reinterpret_cast<Editor::Entry>(*entry)() : nullptr;
    const auto* net = network ? reinterpret_cast<Editor::ProjectNetworkEntry>(*network)() : nullptr;
    if (!api || !api->compatible() || !net || !net->compatible())
        return Engine::fail("Incompatible project module. Run Build Module with the current editor SDK");
    return play(options, keys, *api, *net);
}
}
