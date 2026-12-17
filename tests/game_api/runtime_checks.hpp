#pragma once

#include "../Check.hpp"
#include <Alpha/Engine/Runtime.hpp>

inline void checkRuntime(Alpha::Engine::Runtime& game) {
    using namespace Alpha::Engine;
    CHECK(!MUST(game.hasModule("Missing")));
    CHECK_ERROR(game.loadModule("Missing"));
    CHECK(MUST(game.capabilities()).graphics.backend == GraphicsBackend::None);
    CHECK(!game.input(2).buttons);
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
