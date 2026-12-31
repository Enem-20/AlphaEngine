#include <Alpha/Engine/SceneApplication.hpp>
#include <cstdio>

namespace {
using namespace Alpha::Engine;

struct Speed {
    float unitsPerSecond{};
};

Status simulate() {
    auto runtime = Runtime::create({.workers = 1, .headless = true});
    if (!runtime) return fail(runtime.error());
    auto actor = runtime->createObject("Runner");
    if (!actor) return fail(actor.error());
    if (auto speed = (*actor)->addComponent(Speed{8}); !speed) return fail(speed.error());

    constexpr float dt = 1.f / 32;
    for (int frame = 0; frame < 32; ++frame) {
        auto result = runtime->tick(dt, true, [&] {
            runtime->each<Transform, const Speed>([](Transform& pose, const Speed& speed) {
                pose.position.x += speed.unitsPerSecond * dt;
            });
        });
        if (!result) return result;
    }
    if ((*actor)->transform().position.x != 8) return fail("Unexpected position after one second");
    return {};
}
}

int main() {
    if (auto status = simulate(); !status) {
        std::fprintf(stderr, "Host: %s\n", status.error().c_str());
        return 1;
    }
    std::puts("Runner moved 8 units in one second.");
}
