#include "Check.hpp"
#include "Probe.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Contracts/Rectangle.hpp>
#include <fstream>
#include <limits>

using namespace Alpha::Engine;
namespace fs = std::filesystem;

namespace {
void modulePolicy(const fs::path& directory, const fs::path& first, const fs::path& second) {
    auto runtime = MUST(Runtime::create({.workers = 2, .headless = true}));
    auto& object = *MUST(runtime.createObject("Policy"));
    auto& probe = *MUST(object.addComponent<Probe>());
    auto version = [&](int expected) {
        const int before = probe.process;
        MUST(runtime.tick(1));
        CHECK(probe.process - before == expected);
    };
    auto settings = MUST(runtime.currentSettings());
    auto& policy = settings.hotReload;
    auto apply = [&] { MUST(runtime.applySettings(settings)); };
    MUST(runtime.loadModule(first));
    version(1);

    if constexpr (test::automaticModules) {
        std::error_code error;
        fs::create_directories(directory, error);
        CHECK(!error);
        auto alias = directory / "renamed-plugin";
        alias.replace_extension(first.extension());
        auto time = fs::file_time_type::clock::now();
        auto publish = [&](const fs::path& source) {
            CHECK(fs::copy_file(source, alias, fs::copy_options::overwrite_existing, error));
            fs::last_write_time(alias, time += std::chrono::seconds(2), error);
            CHECK(!error);
        };

        policy.systems["CounterModule"] = false;
        apply();
        publish(second);
        MUST(runtime.watchDirectory(directory));
        version(1);
        version(1);

        policy.systems.clear();
        apply();
        version(1);
        version(2);

        policy.groups["other"] = false;
        apply();
        publish(first);
        version(2);
        version(2);
        policy.systems["CounterModule"] = true;
        apply();
        version(2);
        version(1);

        policy.modules = false;
        apply();
        publish(second);
        version(1);
        version(1);
        policy.modules = true;
        policy.enabled = false;
        apply();
        version(1);
        version(1);
        policy.enabled = true;
        apply();
        version(1);
        version(2);
    }

    policy.enabled = policy.modules = false;
    policy.systems["CounterModule"] = false;
    apply();
    MUST(runtime.loadModule(first));
    version(1);
    MUST(runtime.loadModule(second));
    version(2);
}
}

int main(int argc, char** argv) {
    CHECK(argc == 5);
    std::error_code error;
    const auto root = fs::current_path(error) / "module-data";
    CHECK(!error);
    fs::create_directories(root, error);
    CHECK(!error);
    modulePolicy(root / "policy", argv[1], argv[2]);
    const auto path = root / fs::path(argv[1]).filename();
    auto time = fs::file_time_type::clock::now();
    auto install = [&](int version) {
        CHECK(fs::copy_file(argv[version], path, fs::copy_options::overwrite_existing, error));
        fs::last_write_time(path, time += std::chrono::seconds(2), error);
        CHECK(!error);
    };

    CHECK_ERROR(Runtime::create({.workers = std::numeric_limits<std::size_t>::max()}));
    static int loadedMessages = 0;
    auto runtime = MUST(Runtime::create({
        .workers = 3, .headless = true,
        .onLog = [](std::string_view text) noexcept { if (text.starts_with("Loaded ")) ++loadedMessages; }
    }));
    if constexpr (test::automaticModules) MUST(runtime.watchDirectory(root));
    else CHECK_ERROR(runtime.watchDirectory(root));
    auto& object = *MUST(runtime.createObject("Test"));
    const auto id = object.id();
    auto& p = *MUST(object.addComponent<Probe>());
    const auto* rect = MUST(object.addComponent<Rectangle>());
    CHECK(object.getComponent<Probe>() == &p && object.getComponent<Rectangle>() == rect);
    MUST(object.removeComponent<Rectangle>());
    CHECK(!object.getComponent<Rectangle>() && object.getComponent<Probe>() == &p);
    CHECK_ERROR(object.removeComponent<Rectangle>());
    CHECK_ERROR(runtime.jobs().submit([&] { return runtime.hasModule("CounterModule"); }).get());
    CHECK_ERROR(runtime.loadModule(root / "not-found.dll"));
    CHECK_ERROR(runtime.watchDirectory(root / "not-found"));
    CHECK_ERROR(runtime.jobs().submit([&] { return runtime.createObject("invalid"); }).get());
    CHECK_ERROR(runtime.jobs().submit([&] { return object.removeComponent<Probe>(); }).get());
    CHECK(object.getComponent<Probe>() == &p);
    CHECK_ERROR(object.addComponent<Probe>());
    CHECK_ERROR(object.addBehaviour("Counter"));
    CHECK(runtime.findObject(id) == &object);
    install(1);
    MUST(runtime.tick(1));
    CHECK(!MUST(runtime.hasModule("CounterModule")));
    if constexpr (!test::automaticModules) MUST(runtime.loadModule(path));
    MUST(runtime.tick(1));
    CHECK(MUST(runtime.hasModule("CounterModule")));
    static Runtime* active = &runtime;
    static ServiceReader services;
    MUST(runtime.loadBuiltin([]() noexcept -> const Module* {
        static const Module consumer{
            .name = "Consumer",
            .create = [](const Host* host) noexcept -> void* {
                services = host->services;
                return &services;
            },
            .destroy = [](void*) noexcept {},
            .phase = Phase::MainThread,
            .update = [](void*, float) noexcept {
                CHECK_ERROR(active->unloadModule("Consumer"));
            }
        };
        return &consumer;
    }));
    CHECK(!services.get<ProbeService>("Consumer"));
    CHECK(!services.get<WindowProvider>("CounterModule"));
    auto original = services.get<ProbeService>("CounterModule");
    CHECK(original && original->version() == 1);
    CHECK(p.process == 1 && p.nested == 37);
    CHECK(loadedMessages == int(test::automaticModules));
    const auto handle = MUST(object.addBehaviour("Counter", "keep"));
    unsigned calls = 0;
    MUST(runtime.tick(1, true, [&] {
        CHECK(p.updates == 1 && p.process == 1);
        CHECK(object.transform().position.x == 1);
        ++calls;
    }));
    CHECK(calls == 1);
    CHECK(p.awake == 1 && p.enabled == 1 && p.started == 1 && p.updates == 1);
    CHECK(object.transform().position.x == 1);

    CHECK(object.setEnabled(handle, false));
    MUST(runtime.tick(1));
    CHECK(p.disabled == 1 && p.updates == 1 && p.process == 3);
    CHECK(object.setEnabled(handle, true));
    MUST(runtime.tick(1));
    object.setActive(false);
    MUST(runtime.tick(1));
    CHECK(p.disabled == 2 && p.process == 4);
    object.setActive(true);
    MUST(runtime.tick(1));
    CHECK(p.enabled == 3 && p.started == 1 && p.updates == 3);
    MUST(runtime.tick(1, false));
    CHECK(p.updates == 3 && p.process == 6);

    CHECK_ERROR(runtime.loadModule(argv[4]));
    CHECK_ERROR(runtime.loadModule(argv[3]));
    CHECK(services.get<ProbeService>("CounterModule") == original);
    std::ofstream(path, std::ios::binary) << "broken";
    MUST(runtime.tick(1));
    auto reload = test::automaticModules ? runtime.tick(1) : runtime.loadModule(path);
    if constexpr (!test::automaticModules) MUST(runtime.tick(1));
    CHECK(!reload && !reload.error().empty());
    CHECK(p.updates == 5 && p.awake == 1 && p.destroyed == 0);

    install(2);
    MUST(runtime.tick(1));
    if constexpr (!test::automaticModules) MUST(runtime.loadModule(path));
    MUST(runtime.tick(1));
    CHECK(p.destroyed == 1 && p.disabled == 3);
    CHECK(p.awake == 2 && p.started == 2 && p.updates == 7);
    CHECK(object.getComponent<Probe>() == &p && object.transform().position.x == 8);
    auto updated = services.get<ProbeService>("CounterModule");
    CHECK(updated && updated->version() == 2 && original->version() == 1);
    CHECK(runtime.unloadModule("CounterModule"));
    CHECK(!services.get<ProbeService>("CounterModule"));
    CHECK(updated->version() == 2 && original->version() == 1);
    updated.reset();
    original.reset();
    install(2);
    MUST(runtime.tick(1));
    MUST(runtime.tick(1));
    CHECK(!MUST(runtime.hasModule("CounterModule")));
    CHECK(p.updates == 7 && p.destroyed == 2);
    MUST(runtime.loadModule(path));
    MUST(runtime.tick(1));
    CHECK(p.updates == 8 && p.awake == 3 && object.transform().position.x == 10);
    CHECK(object.removeBehaviour(handle) && p.destroyed == 3);
    CHECK(!object.removeBehaviour(handle));
    CHECK(object.removeComponent<Probe>() && !object.getComponent<Probe>());
    CHECK(runtime.destroyObject(id) && !runtime.findObject(id));
    CHECK(!runtime.destroyObject(id));
    CHECK_ERROR(runtime.tick(-1));
    CHECK_ERROR(runtime.jobs().submit([&] { return runtime.tick(0); }).get());
    auto failed = runtime.tick(42);
    CHECK(!failed && failed.error() == "Nested plugin failure");
    MUST(runtime.tick(0));
    CHECK(!runtime.shouldQuit());
    runtime.requestQuit();
    CHECK(runtime.shouldQuit());
}
