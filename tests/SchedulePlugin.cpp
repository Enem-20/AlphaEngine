#include <Alpha/Engine/Script.hpp>

#include <atomic>
#include <thread>

using namespace Alpha::Engine;

struct ScheduleCamera {
    static constexpr auto type = "stable-camera";
    int position{};
};

namespace {
ScheduleCamera primary, secondary;
std::atomic_flag inCamera{};

class Observer {
    const ScheduleCamera* camera{&primary};
public:
    void Update(ScriptContext& ctx, float) {
        ctx.transform().position.x = static_cast<float>(camera->position);
    }
};

class Move {
    ScheduleCamera* camera{};
public:
    void Awake() { camera = &primary; }
    Status Update(ScriptContext& ctx, float) {
        camera = camera == &primary ? &secondary : &primary;
        if (inCamera.test_and_set()) return fail("Concurrent camera callbacks");
        const auto value = camera->position;
        std::this_thread::yield();
        camera->position = value + 1;
        inCamera.clear();
        auto total = ctx.shared().add("ordered", 1);
        if (!total) return std::unexpected(std::move(total).error());
        ctx.transform().position.y = static_cast<float>(*total);
        return {};
    }
};

struct Light { unsigned intensity; };
struct Sun {
    Light* target{};
    void Update(float) {}
};
struct Link {
    Light* target{};
    const ScheduleCamera* camera{};
    void Update(float) {}
};
}

ALPHA_MODULE const Module* alphaModule() noexcept {
    static constexpr Behaviour descriptors[]{
        script<Move>("Move"), script<Observer>("Observer"), script<Sun>("Sun"), script<Link>("Link")
    };
    static const Module module{.name = "SchedulePlugin", .behaviours = descriptors,
                               .behaviourCount = std::size(descriptors)};
    return &module;
}
