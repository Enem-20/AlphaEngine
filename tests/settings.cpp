#include "Check.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Engine/Module.hpp>

#include <chrono>
#include <filesystem>
#include <future>
#include <thread>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

namespace {

#if ALPHA_DOCUMENT_FORMATS
Runtime* currentRuntime{};
bool notifyArmed{}, destroyed{};
unsigned notifications{}, releases{};
int token;

template<bool first> const Module* listener() noexcept {
    static const SettingsSection section{
        .name = first ? "First" : "Second",
        .prepare = [](const char* bytes, std::size_t size, detail::SettingText write, void* out) noexcept -> void* {
            if (notifyArmed) {
                CHECK_ERROR(currentRuntime->unloadModule("Second"));
                MUST(currentRuntime->settings().get<VideoSettings>());
            }
            write(out, bytes, size);
            return &token;
        },
        .notify = [](void*, const void*) noexcept {
            if (!notifyArmed) return;
            CHECK(!destroyed);
            ++notifications;
            if constexpr (first) {
                CHECK_ERROR(currentRuntime->unloadModule("First"));
                CHECK_ERROR(currentRuntime->unloadModule("Second"));
                CHECK_ERROR(currentRuntime->loadBuiltin(listener<false>));
                CHECK_ERROR(currentRuntime->applySettings({}));
                CHECK_ERROR(currentRuntime->shutdown());
                auto handle = currentRuntime->settings();
                CHECK_ERROR(handle.setBool("recursive", true));
                auto job = currentRuntime->jobs().submit([handle] { return handle.setBool("worker", true); });
                CHECK(job.wait_for(std::chrono::seconds(3)) == std::future_status::ready);
                MUST(job.get());
            }
        },
        .release = [](void*) noexcept {
            if (!notifyArmed) return;
            CHECK(!destroyed);
            ++releases;
            CHECK_ERROR(currentRuntime->unloadModule("Second"));
        }
    };
    static const Module api{
        .name = section.name,
        .create = [](const Host*) noexcept -> void* { return &token; },
        .destroy = [](void*) noexcept { if constexpr (!first) destroyed = true; },
        .settings = &section
    };
    return &api;
}

void notificationLifetime() {
    auto runtime = MUST(Runtime::create({.workers = 2, .headless = true}));
    currentRuntime = &runtime;
    MUST(runtime.loadBuiltin(listener<false>));
    notifyArmed = true;
    MUST(runtime.loadBuiltin(listener<true>));
    CHECK(MUST(runtime.settings().getBool("worker")));
    CHECK(notifications == 1 && releases == 1);
    notifications = releases = 0;
    notifyArmed = false;
    MUST(runtime.settings().setBool("worker", false));
    auto settings = MUST(runtime.currentSettings());
    for (auto name : {"First", "Second"}) settings.game[name] = Alpha::Json::Object{{"enabled", true}};
    notifyArmed = true;
    MUST(runtime.applySettings(settings));
    CHECK(MUST(runtime.settings().getBool("worker")));
    notifyArmed = false;
    CHECK(!destroyed && notifications == 2 && releases == 2);
    MUST(runtime.unloadModule("Second"));
    CHECK(destroyed);
    currentRuntime = nullptr;
}

struct Controls {
    std::string layout;
    int sensitivity;
    bool invertY;
    bool operator==(const Controls&) const = default;
};

void documents(const fs::path& root) {
    const auto partial = MUST(decodeDocument(R"({
        "graphics": {"maxFps": 120, "vsync": false},
        "hotReload": {"groups": {"graphics": false}, "assets": {"shaders": true}},
        "game": {"controls": {"layout": "left", "sensitivity": 3, "invertY": true}}
    })", "json"));
    for (const std::string format : {"json", "cbor"}) {
        const auto file = root / ("partial." + format);
        MUST(writeDocumentFile(file, MUST(encodeDocument(partial, format))));
        auto loaded = MUST(loadSettings(file));
        CHECK(loaded.hotReload.moduleEnabled("AlphaLua") && !loaded.hotReload.moduleEnabled("AlphaRenderer"));
        CHECK(loaded.hotReload.resourceEnabled("a.ashader") && !loaded.hotReload.resourceEnabled("a.png"));
        CHECK(loaded.graphics.maxFps == 120 && loaded.graphics.mode() == PresentMode::Immediate);
        CHECK(loaded.graphics.msaaSamples == 1);
        CHECK(loaded.graphics.width == 1280 && loaded.graphics.height == 720);
        CHECK(loaded.graphics.backend == "auto" && loaded.performance.workers == 0);
        CHECK(MUST(loaded.get<Controls>("controls")) == Controls{"left", 3, true});
        CHECK_ERROR(loaded.get<int>("controls"));
        CHECK_ERROR(loaded.get<Controls>("missing"));
        MUST(loaded.set("controls", Controls{"right", 5, false}));
        MUST(loaded.set("language", std::string("ru")));
        MUST(saveSettings(file, loaded));
        const auto saved = MUST(loadSettings(file));
        CHECK(saved.hotReload == loaded.hotReload);
        CHECK(MUST(saved.get<Controls>("controls")) == Controls{"right", 5, false});
        CHECK(MUST(saved.get<std::string>("language")) == "ru");
    }

    const auto invalid = root / "invalid.json";
    for (auto text : {"[]", R"({"graphics":false})", R"({"graphics":{"maxFPS":60}})",
                      R"({"performance":{"workers":-1}})", R"({"performance":{"workers":200000}})",
                      R"({"graphics":{"width":0}})", R"({"hotReload":{"modules":1}})",
                      R"({"hotReload":{"assets":{"shdaers":true}}})",
                      R"({"hotReload":{"groups":{"unknown":false}}})",
                      R"({"graphics":{"msaaSamples":3}})", R"({"graphics":{"msaaSamples":2.5}})",
                      R"({"graphics":{"vsync":"false"}})", R"({"graphi":{}})"}) {
        MUST(writeDocumentFile(invalid, text));
        CHECK_ERROR(loadSettings(invalid));
    }
}
#endif

void runtimeSettings(const fs::path& file) {
    GameSettings initial;
    initial.performance.workers = 2;
    initial.performance.adaptive = false;
    initial.graphics = {.backend = "vk10", .presentMode = "mailbox", .maxFps = 90,
                        .fullscreen = true, .width = 960, .height = 540, .msaaSamples = 4};
#if ALPHA_DOCUMENT_FORMATS
    MUST(initial.set("controls", Controls{"left", 4, true}));
#endif
    CHECK_ERROR(loadSettings(file));
    MUST(saveSettings(file, initial));
    Config config{.headless = true, .settingsFile = file, .watchSettings = false};
    MUST(config.applySettings(MUST(loadSettings(file))));
    CHECK(config.graphics.backend == GraphicsBackend::Vulkan);
    CHECK(!config.graphics.timelineSemaphore && !config.graphics.synchronization2 && !config.graphics.bindlessTextures);
    CHECK(config.width == 960 && config.height == 540 && config.fullscreen);
    CHECK(config.presentMode == PresentMode::Mailbox && config.maxFps == 90);
    CHECK(config.msaaSamples == 4);
    CHECK(!config.adaptive && config.workers == 2 && config.headless && config.settingsFile == file);

    auto invalid = initial;
    invalid.graphics.maxFps = 200;
    invalid.graphics.backend = "invalid";
    CHECK_ERROR(config.applySettings(invalid));
    CHECK(config.maxFps == 90 && config.graphics.backend == GraphicsBackend::Vulkan);
    invalid.graphics.backend = "gl33";
    invalid.graphics.presentMode = "invalid";
    CHECK_ERROR(saveSettings(file, invalid));
    CHECK(MUST(loadSettings(file)).graphics.maxFps == 90);

    auto runtime = MUST(Runtime::create(config));
    const auto settings = runtime.settings();
    CHECK(settings.maxFps() == 90 && !settings.restartRequired());
    auto next = MUST(runtime.currentSettings());
    CHECK(next.graphics.backend == "vk10" && next.graphics.mode() == PresentMode::Mailbox);
    CHECK(next.graphics.msaaSamples == 4);
    next.graphics.msaaSamples = 8;
    MUST(runtime.applySettings(next));
    CHECK(settings.restartRequired() && MUST(runtime.currentSettings()).graphics.msaaSamples == 8);
    MUST(runtime.saveSettings());
    CHECK(MUST(loadSettings(file)).graphics.msaaSamples == 8);
    next.graphics.msaaSamples = 3;
    CHECK_ERROR(runtime.applySettings(next));
    CHECK(settings.restartRequired() && MUST(runtime.currentSettings()).graphics.msaaSamples == 8);
    next.graphics.msaaSamples = 4;
    MUST(runtime.applySettings(next));
    CHECK(!settings.restartRequired());
    CHECK(next.graphics.fullscreen && next.performance.workers == 2);
    CHECK(!next.performance.adaptive && !runtime.jobs().adaptive());
    next.performance.adaptive = true;
#if ALPHA_DOCUMENT_FORMATS
    auto graphics = MUST(settings.get<VideoSettings>());
    CHECK(graphics.maxFps == 90 && graphics.mode() == PresentMode::Mailbox);
    CHECK(graphics.msaaSamples == 4);
    CHECK(MUST(settings.get<PerformanceSettings>()).workers == 2);
    auto policy = MUST(settings.get<HotReloadSettings>());
    policy.files["ui/hud.json"] = false;
    MUST(settings.set(policy));
    MUST(runtime.tick(0));
    CHECK(!MUST(settings.get<HotReloadSettings>()).resourceEnabled("ui/hud.json"));
    policy.files.clear();
    MUST(settings.set(policy));
    MUST(runtime.tick(0));
    CHECK(MUST(settings.get<HotReloadSettings>()).files.empty());
    graphics.maxFps = 120;
    MUST(settings.set(graphics));
    CHECK_ERROR(settings.set(PerformanceSettings{200000}));
    CHECK(settings.maxFps() == 90);
    MUST(runtime.tick(0));
    CHECK(settings.maxFps() == 120);
    CHECK(MUST(next.get<Controls>("controls")) == Controls{"left", 4, true});
    MUST(next.set("controls", Controls{"right", 2, false}));
#endif
    next.graphics.maxFps = 144;
    next.graphics.width = 800;
    next.graphics.fullscreen = false;
    next.graphics.presentMode = "fifo";
    next.graphics.vsync = false;
    MUST(runtime.applySettings(next));
    CHECK(settings.maxFps() == 144 && !settings.restartRequired());
    CHECK(runtime.jobs().adaptive());
    CHECK(MUST(runtime.currentSettings()).graphics.mode() == PresentMode::Fifo);
    MUST(runtime.saveSettings());
    const auto saved = MUST(loadSettings(file));
    CHECK(saved.performance.adaptive);
    CHECK(saved.graphics.width == 800 && !saved.graphics.fullscreen && saved.graphics.maxFps == 144);
    CHECK(saved.graphics.msaaSamples == 4);
#if ALPHA_DOCUMENT_FORMATS
    CHECK(MUST(saved.get<Controls>("controls")) == Controls{"right", 2, false});
#endif

    next.performance.workers = 1;
    MUST(runtime.applySettings(next));
    CHECK(settings.restartRequired() && runtime.jobs().workerCount() == 2);
    CHECK(MUST(runtime.currentSettings()).performance.workers == 1);
    next.performance.workers = 2;
    next.graphics.backend = "gl33";
    MUST(runtime.applySettings(next));
    CHECK(settings.restartRequired());
    invalid.graphics.presentMode = "auto";
    invalid.graphics.height = 0;
    CHECK_ERROR(runtime.applySettings(invalid));
    CHECK(settings.maxFps() == 144 && settings.restartRequired());
    CHECK(MUST(runtime.currentSettings()).graphics.height == 540);
    MUST(runtime.reloadSettings());
    CHECK(!settings.restartRequired() && MUST(runtime.currentSettings()).graphics.backend == "vk10");

    MUST(runtime.jobs().submit([&] {
        CHECK_ERROR(runtime.currentSettings());
        CHECK_ERROR(runtime.applySettings(initial));
        CHECK_ERROR(runtime.saveSettings());
        CHECK_ERROR(runtime.reloadSettings());
        MUST(settings.setMaxFps(75));
        return settings.save();
    }).get());
    MUST(settings.save());
    CHECK_ERROR(settings.reload());
    CHECK(settings.maxFps() == 75 && MUST(loadSettings(file)).graphics.maxFps == 144);
    MUST(runtime.tick(0));
    CHECK(MUST(loadSettings(file)).graphics.maxFps == 75);
    MUST(settings.setMaxFps(0));
    MUST(runtime.jobs().submit([settings] { return settings.reload(); }).get());
    CHECK_ERROR(settings.save());
    CHECK(MUST(runtime.currentSettings()).graphics.maxFps == 0);
    MUST(runtime.tick(0));
    CHECK(settings.maxFps() == 75);

    MUST(writeDocumentFile(file, "broken"));
    CHECK_ERROR(runtime.reloadSettings());
    MUST(settings.reload());
    CHECK_ERROR(runtime.tick(0));
    MUST(runtime.tick(0));
    CHECK(settings.maxFps() == 75 && !settings.restartRequired());
    CHECK(MUST(runtime.currentSettings()).graphics.width == 800);
    MUST(runtime.saveSettings());
    CHECK(MUST(loadSettings(file)).graphics.maxFps == 75);
}

#ifndef ALPHA_DISABLE_HOT_RELOAD
void autoReload(const fs::path& file) {
    using namespace std::chrono_literals;
    auto runtime = MUST(Runtime::create({.workers = 1, .headless = true, .maxFps = 30, .settingsFile = file, .watchSettings = true}));
    auto next = MUST(runtime.currentSettings());
    const auto poll = [&] {
        std::this_thread::sleep_for(175ms);
        return runtime.tick(0);
    };
    next.graphics.maxFps = 60;
    MUST(saveSettings(file, next));
    MUST(runtime.tick(0));
    CHECK(runtime.settings().maxFps() == 30);
    MUST(poll());
    CHECK(runtime.settings().maxFps() == 60);
    MUST(writeDocumentFile(file, "broken"));
    MUST(poll());
    CHECK_ERROR(poll());
    CHECK(runtime.settings().maxFps() == 60);

    next.graphics.maxFps = 120;
    MUST(saveSettings(file, next));
    MUST(poll());
    MUST(poll());
    CHECK(runtime.settings().maxFps() == 120 && !runtime.settings().restartRequired());
    next.hotReload.settings = false;
    MUST(runtime.applySettings(next));
    next.graphics.maxFps = 90;
    MUST(saveSettings(file, next));
    MUST(poll());
    MUST(poll());
    CHECK(runtime.settings().maxFps() == 120);
    MUST(runtime.reloadSettings());
    CHECK(runtime.settings().maxFps() == 90);
}
#endif

}

int main() {
#if ALPHA_DOCUMENT_FORMATS
    notificationLifetime();
#endif
    CHECK(Config{}.watchSettings == bool(ALPHA_TEST_SETTINGS_WATCH));
    const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
    std::error_code ec;
    const auto root = fs::temp_directory_path(ec) / ("alpha-settings-" + std::to_string(id));
    CHECK(!ec && fs::create_directory(root, ec));
    CHECK_ERROR(Runtime::create({.workers = 200000, .headless = true}));
    for (auto samples : {0u, 3u, 63u, 128u}) {
        CHECK_ERROR(Runtime::create({.workers = 1, .headless = true, .msaaSamples = samples}));
        GameSettings invalid;
        invalid.graphics.msaaSamples = samples;
        CHECK_ERROR(saveSettings(root / "invalid.asav", invalid));
    }
    struct OldVideo {
        std::string backend = "gl21";
        bool vsync = false;
        std::string presentMode = "auto";
        std::uint32_t maxFps = 60;
        bool fullscreen = false;
        std::uint32_t width = 800, height = 600;
    };
    struct Old {
        OldVideo graphics;
        struct Performance { std::size_t workers = 3; } performance;
#if ALPHA_DOCUMENT_FORMATS
        Alpha::Json::Object game;
#endif
    };
    const auto oldFile = root / "previous.asav";
    MUST(saveFile(oldFile, Old{}));
    auto legacy = MUST(loadSettings(oldFile));
    CHECK(legacy.performance.workers == 3 && legacy.performance.adaptive);
    CHECK(legacy.graphics.msaaSamples == 1 && legacy.graphics.backend == "gl21");
    struct Previous {
        OldVideo graphics;
        PerformanceSettings performance{2, false};
#if ALPHA_DOCUMENT_FORMATS
        Alpha::Json::Object game{{"language", "ru"}};
#endif
    };
    MUST(saveFile(oldFile, Previous{}));
    const auto upgraded = MUST(loadSettings(oldFile));
    CHECK(upgraded.performance.workers == 2 && !upgraded.performance.adaptive);
    CHECK(upgraded.graphics.msaaSamples == 1 && upgraded.graphics.width == 800);
    struct Previous034 {
        VideoSettings graphics{.maxFps = 75};
        PerformanceSettings performance;
#if ALPHA_DOCUMENT_FORMATS
        Alpha::Json::Object game;
#endif
    };
    MUST(saveFile(oldFile, Previous034{}));
    auto converted = MUST(loadSettings(oldFile));
    CHECK(converted.graphics.maxFps == 75 && converted.hotReload == HotReloadSettings{});
#if ALPHA_DOCUMENT_FORMATS
    CHECK(MUST(upgraded.get<std::string>("language")) == "ru");
#endif
#ifndef _WIN32
    {
        CHECK(fs::create_directories(root / "target" / "child", ec));
        fs::create_directory_symlink(root / "target" / "child", root / "link", ec);
        CHECK(!ec);
        auto runtime = MUST(Runtime::create({.workers = 1, .headless = true,
                                            .settingsFile = root / "link" / ".." / "game.asav"}));
        MUST(runtime.saveSettings());
        CHECK(fs::exists(root / "target" / "game.asav", ec));
        CHECK(!fs::exists(root / "game.asav", ec));
        MUST(runtime.reloadSettings());
    }
#endif
    {
        auto runtime = MUST(Runtime::create({.workers = 1, .headless = true}));
        CHECK_ERROR(runtime.saveSettings());
        CHECK_ERROR(runtime.reloadSettings());
        CHECK_ERROR(runtime.settings().save());
        CHECK_ERROR(runtime.settings().reload());
    }
    runtimeSettings(root / "settings.asav");
#if ALPHA_DOCUMENT_FORMATS
    documents(root);
    runtimeSettings(root / "settings.json");
    runtimeSettings(root / "settings.cbor");
#else
    CHECK_ERROR(saveSettings(root / "settings.json", {}));
    CHECK_ERROR(saveSettings(root / "settings.cbor", {}));
#endif
#ifdef ALPHA_DISABLE_HOT_RELOAD
    CHECK(!Config{}.watchSettings);
    CHECK_ERROR(Runtime::create({.workers = 1, .headless = true, .watchSettings = true}));
#else
    autoReload(root / "watched.asav");
#endif
    fs::remove_all(root, ec);
    CHECK(!ec);
}
