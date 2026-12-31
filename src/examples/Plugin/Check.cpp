#include <Alpha/Engine/Runtime.hpp>
#include <cstdio>

using namespace Alpha::Engine;

namespace {
Status check(const char* path) {
    auto game = Runtime::create({.workers = 1, .headless = true});
    if (!game) return fail(game.error());
    if (auto status = game->loadModule(path); !status) return status;

    auto right = game->createObject("Right");
    if (!right) return fail(right.error());
    auto left = game->createObject("Left");
    if (!left) return fail(left.error());
    if (auto status = (*right)->addBehaviour("Example.Drift"); !status) return fail(status.error());
    if (auto status = (*left)->addBehaviour("Example.Drift", "left"); !status) return fail(status.error());

    auto step = [&](float expected) -> Status {
        if (auto status = game->tick(0.125f); !status) return status;
        if ((*right)->transform().position.x != expected || (*left)->transform().position.x != -expected)
            return fail("Unexpected position after Example.Drift update");
        return {};
    };
    if (auto status = step(0.25f); !status) return status;
    if (auto status = game->loadModule(path); !status) return status;
    if (auto status = step(0.5f); !status) return status;
    if (auto status = game->unloadModule("DriftPlugin"); !status) return status;
    return step(0.5f);
}
}

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "Usage: DriftCheck <plugin>\n");
        return 2;
    }
    if (auto status = check(argv[1]); !status) {
        std::fprintf(stderr, "DriftCheck: %s\n", status.error().c_str());
        return 1;
    }
}
