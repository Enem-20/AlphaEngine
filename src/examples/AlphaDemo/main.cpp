#include <Alpha/Contracts/IO.hpp>
#include "Showcase.hpp"
#include <Alpha/Engine/GameLoop.hpp>

using namespace Alpha::Engine;

int main(int argc, char** argv) {
    Demo::Options options;
    return Game::launch(argc, argv, "AlphaDemo", [&](Runtime& game, Game::Launch& launch) -> Status {
        if (launch.config.headless && !launch.frames) launch.frames = 180;
        Demo::Showcase demo(game, launch, options);
        if (auto status = demo.start(); !status) return status;

        auto stats = Game::loop(game, launch, [&](float dt) -> Status {
            if (auto status = demo.update(dt); !status) return status;
            if (auto status = game.tick(dt); !status)
                Alpha::IO::err() << launch.name << ": " << status.error() << '\n';
            return demo.controls();
        });
        if (!stats) return fail(std::move(stats).error());
        return demo.finish(*stats);
    }, options);
}
