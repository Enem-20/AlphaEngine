#include <Alpha/Engine/ResourceInjector.hpp>
#include <cstdio>

using namespace Alpha::Engine;

struct Camera {
    int fov;
};

class Player {
    Camera* camera = nullptr;
    ResourceManager* resources = nullptr;
public:
    int fieldOfView() const { return camera->fov; }
    bool attachedTo(const ResourceManager& registry) const { return resources == &registry; }
};

Status run() {
    ResourceManager manager;
    ResourceInjector injector(manager);
    auto camera = manager.create<Camera>("main", 75);
    if (!camera) return std::unexpected(std::move(camera).error());
    auto player = injector.addResource("player", Player{});
    if (!player) return std::unexpected(std::move(player).error());
    if (!(*player)->attachedTo(manager) || (*player)->fieldOfView() != 75) return fail("Injection failed");
    std::printf("Player FOV %d\n", (*player)->fieldOfView());

    auto map = manager.create<Camera>("map", 45);
    if (!map) return std::unexpected(std::move(map).error());
    if (auto bound = injector.bind("observer", "camera", "map"); !bound) return bound;
    auto observer = injector.addResource("observer", Player{});
    if (!observer) return std::unexpected(std::move(observer).error());
    if ((*observer)->fieldOfView() != 45) return fail("Wrong map camera");
    std::printf("Observer FOV %d\n", (*observer)->fieldOfView());
    return {};
}

int main() {
    if (auto result = run(); !result) {
        std::fprintf(stderr, "%s\n", result.error().c_str());
        return 1;
    }
}
