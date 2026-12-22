#pragma once

#include "../Check.hpp"
#include "runtime_probe.hpp"
#include <Alpha/Engine/Runtime.hpp>
#include <Alpha/Contracts/Rectangle.hpp>
#include <any>
#include <chrono>
#include <future>
#include <thread>

inline void checkIteration(Alpha::Engine::Runtime& game) {
    using namespace Alpha::Engine;
    auto empty = MUST(game.serializeGame());
    auto first = MUST(game.createObject("first"))->id();
    auto second = MUST(game.createObject("second"))->id();
    unsigned count = 0;
    game.each<Transform>([&](Transform&) {
        if (++count != 1) return;
        MUST(game.destroyObject(second));
        MUST(game.createObject("replacement"));
        unsigned nested = 0;
        game.each([&] { ++nested; });
        CHECK(nested == 2);
    });
    CHECK(count == 1);
    auto saved = MUST(game.serializeGame());
    count = 0;
    unsigned inner = 0;
    game.each<const Transform>([&](const Transform&) {
        ++count;
        game.each([&] {
            ++inner;
            MUST(game.deserializeGame(saved));
        });
    });
    CHECK(count == 1 && inner == 1);
    count = 0;
    game.each([&] {
        if (++count == 1) MUST(game.destroyObject(first));
    });
    CHECK(count == 2);
    MUST(game.deserializeGame(empty));
}

inline void checkOperations(Alpha::Engine::Runtime& game) {
    using namespace Alpha::Engine;
    test::probe = {};
    auto snapshot = MUST(game.serializeGame());
    auto* object = MUST(game.createObject("probe"));
    auto id = object->id();
    MUST(game.jobs().submit([&]() -> Status {
        CHECK_ERROR(game.createObject("worker"));
        CHECK_ERROR(game.destroyObject(id));
        CHECK(!game.findObject(id));
        object->setActive(false);
        CHECK_ERROR(object->addComponent(Rectangle{}));
        CHECK_ERROR(object->removeComponent<Rectangle>());
        CHECK_ERROR(game.serializeGame());
        CHECK_ERROR(game.deserializeGame(snapshot));
        return {};
    }).get());
    CHECK(game.findObject(id) == object && object->active() && !object->getComponent<Rectangle>());
    MUST(game.tick(0, false, [&] {
        CHECK_ERROR(game.serializeGame());
        CHECK_ERROR(game.deserializeGame(snapshot));
        CHECK_ERROR(game.loadBuiltin(test::geometryRenderer));
    }));
    CHECK(!test::probe.creates);
    test::probe.context = &game;
    test::probe.onCreate = [](void* context) {
        auto& runtime = *static_cast<Runtime*>(context);
        CHECK_ERROR(runtime.tick(.016f));
        CHECK_ERROR(runtime.shutdown());
        CHECK_ERROR(runtime.createObject("loading"));
        CHECK_ERROR(runtime.serializeGame());
    };
    CHECK(game.draw().fill(0, 0, 4, 4, 0xffffff));
    MUST(game.loadBuiltin(test::geometryRenderer));
    test::probe.onCreate = nullptr;
    test::probe.context = nullptr;
    CHECK(test::probe.creates == 1 && !game.shouldQuit());
    CHECK(game.draw().frame().count == 1);
    auto task = game.jobs().submit([] { return 42; });
    CHECK(task.valid() && task.get() == 42);
    MUST(game.tick(0));
    CHECK(MUST(game.capabilities()).nativeGeometry);
#if ALPHA_PACKED_GAME
    MUST(object->addComponent(Rectangle{}));
    MUST(game.tick(0));
    CHECK(test::probe.objects == 1 && test::probe.commands == 0);
#endif
    MUST(game.loadBuiltin(test::commandRenderer));
    CHECK(!MUST(game.capabilities()).nativeGeometry);
    MUST(game.tick(0));
#if ALPHA_PACKED_GAME
    CHECK(test::probe.objects == 0 && test::probe.commands == 1);
#endif
    MUST(game.unloadModule("RuntimeProbe"));
    CHECK(test::probe.destroys == 2);
    MUST(game.destroyObject(id));
}

inline void checkRuntime(Alpha::Engine::Runtime& game) {
    using namespace Alpha::Engine;
    CHECK(!MUST(game.hasModule("Missing")));
    CHECK_ERROR(game.loadModule("Missing"));
    CHECK(MUST(game.capabilities()).graphics.backend == GraphicsBackend::None);
    CHECK(!game.input(2).buttons);
    checkIteration(game);
    checkOperations(game);
    alignas(4) unsigned char samples[4][16]{};
    samples[3][1] = 1;
    auto sound = MUST(game.audio().uploadSound(samples, sizeof(samples)));
    MUST(game.audio().play(sound, 22050));
    CHECK(!game.ui().size());
    CHECK(&game.meshes() == &game.meshes());
    for (int i = 0; i < 21; ++i) CHECK(game.draw().fill(i, 0, 6, 6, 0x142040));
    auto self = game.draw().frame();
    CHECK_ERROR(game.draw().append(self));
    CHECK_ERROR(game.tick(.1f, self));
    CHECK_ERROR(game.jobs().submit([&] { return game.tick(0); }).get());
    CHECK_ERROR(game.tick(-1.f));
    CHECK_ERROR(game.tick(.1f, RenderFrame{.count = 1}));
    CHECK_ERROR(game.tick(.1f, RenderFrame{.pageCount = 1}));
    CHECK_ERROR(game.tick(.1f, RenderFrame{.window = ~0u}));
    CHECK_ERROR(game.tick(.1f, RenderFrame{.objectCount = 1}));
    RenderObject object{};
    CHECK_ERROR(game.tick(.1f, RenderFrame{.objects = &object, .objectCount = 1}));
    DrawCommand command{};
    command.w = 1;
    command.surface.page = 1;
    CHECK_ERROR(game.tick(.1f, RenderFrame{.commands = &command, .count = 1}));
    CHECK(game.draw().frame().count == 21);
    std::uint16_t texel = pixel(0xffffff);
    CHECK(MUST(game.overlay().bind(TexturePage{&texel, 1, 1, 1})) == 0);
    CHECK(game.overlay().draw(Transform{}, Sprite{0, 0, 1, 1}));
    unsigned calls = 0;
    MUST(game.tick(.1f, false, [&] {
        CHECK_ERROR(game.tick(0));
        CHECK_ERROR(game.shutdown());
        CHECK(game.overlay().fill(0, 0, 3, 3, 0x808080));
        ++calls;
    }));
    CHECK(calls == 1 && !game.draw().frame().count && !game.overlay().frame().count);
    auto failed = game.tick(.1f, true, [&]() -> Status {
        CHECK(game.draw().fill(0, 0, 6, 6, 0x142040));
        return fail("cancel frame");
    });
    CHECK(!failed && failed.error() == "cancel frame" && !game.draw().frame().count);
    MUST(game.tick(.1f, RenderFrame{}));
}

inline void checkShutdown(Alpha::Engine::Runtime& game) {
    using namespace Alpha::Engine;
    using namespace std::chrono_literals;
    auto resources = game.resources();
    auto preferences = game.settings();
    MUST(preferences.setMaxFps(30));
    MUST(resources.add("shutdown-before", 5));
    auto& audio = game.audio();
    MUST(game.loadBuiltin(test::commandRenderer));
    auto destroyed = test::probe.destroys;
    CHECK_ERROR(game.jobs().submit([&] { return game.shutdown(); }).get());
    CHECK(MUST(game.capabilities()).workers == 2);
    std::promise<void> started;
    auto task = game.jobs().submit([&] {
        started.set_value();
        std::this_thread::sleep_for(40ms);
    });
    CHECK(started.get_future().wait_for(5s) == std::future_status::ready);
    MUST(game.shutdown());
    CHECK(task.wait_for(0s) == std::future_status::ready);
    task.get();
    MUST(game.shutdown());
    CHECK(game.shouldQuit());
    CHECK_ERROR(preferences.setMaxFps(60));
    CHECK_ERROR(game.settings().setMaxFps(90));
    CHECK(preferences.maxFps() == 30);
    CHECK_ERROR(preferences.save());
    CHECK_ERROR(preferences.reload());
#if ALPHA_DOCUMENT_FORMATS
    CHECK_ERROR(preferences.setBool("late", true));
    CHECK_ERROR(preferences.set(VideoSettings{}));
#endif
    CHECK(test::probe.destroys == destroyed + 1);
    CHECK_ERROR(resources.add("shutdown-after", 6));
    CHECK_ERROR(game.resources().add("shutdown-fresh", 7));
    alignas(4) unsigned char samples[4][16]{};
    samples[3][1] = 1;
    CHECK_ERROR(audio.uploadSound(samples, sizeof(samples)));
    CHECK_ERROR(game.audio().open(true));
    CHECK_ERROR(game.tick(0));
    CHECK_ERROR(game.createObject("late"));
    CHECK_ERROR(game.graphicsInfo());
    CHECK_ERROR(game.capabilities());
    CHECK_ERROR(game.hasModule("Missing"));
    CHECK(!game.jobs().submit([] { return 1; }).valid());
    CHECK(!game.jobs().submit([] { return std::any{42}; }).valid());
    CHECK(!game.jobs().submit([] { CHECK(false); }).valid());
    CHECK_ERROR(game.jobs().submit([]() -> Result<int> { return 42; }).get());
    CHECK_ERROR(game.jobs().submit([] { return Alpha::Engine::Status{}; }).get());
    CHECK_ERROR(game.jobs().parallelFor(1, [](auto) {}));
}
