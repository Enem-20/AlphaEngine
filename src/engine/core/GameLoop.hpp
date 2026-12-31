#pragma once

#include <Alpha/Engine/Launch.hpp>
#include <Alpha/Engine/detail/ScriptReflection.hpp>
#include <chrono>
#include <cstddef>
#include <Alpha/Contracts/IO.hpp>
#include <type_traits>

namespace Alpha::Engine::Game {

struct Statistics {
    unsigned frames{};
    double seconds{};
};

template<class Step>
[[nodiscard]] Result<Statistics> loop(Runtime& game, const Launch& options, Step&& step) {
    using Clock = std::chrono::steady_clock;
    const auto begin = Clock::now();
    auto last = begin;
    unsigned frames = 0;
    while (!game.shouldQuit() && (!options.frames || frames < options.frames)) {
        const auto now = Clock::now();
        const float dt = options.config.headless || !frames
            ? 1.f / 60 : std::chrono::duration<float>(now - last).count();
        if (auto status = step(dt); !status) return fail(std::move(status).error());
        last = now;
        ++frames;
    }
    return Statistics{frames, std::chrono::duration<double>(Clock::now() - begin).count()};
}

[[nodiscard]] inline Result<Statistics> loop(Runtime& game, const Launch& options) {
    return loop(game, options, [&](float dt) { return game.tick(dt); });
}

template<class Play, class Options = StandardOptions>
int launch(int argc, char** argv, const char* name, Play&& play, Options&& options = {}) {
    auto report = [&](const auto& result) {
        Alpha::IO::err() << name << ": " << result.error() << '\n';
        return 1;
    };
    auto setup = parseLaunch(argc, argv, name, options);
    if (!setup) return report(setup);
    auto game = create(argc ? argv[0] : nullptr, setup->config);
    if (!game) return report(game);
    auto status = play(*game, *setup);
    auto stopped = game->shutdown();
    if (!status) return report(status);
    return stopped ? 0 : report(stopped);
}

template<class Start, class Update = std::nullptr_t>
int run(int argc, char** argv, Start&& start, Update&& update = nullptr) {
    return launch(argc, argv, "Game", [&](Runtime& game, const Launch& options) -> Status {
        if (auto status = detail::invokeChecked(start, game); !status) return status;
        auto result = loop(game, options, [&](float dt) -> Status {
            if constexpr (!std::is_null_pointer_v<std::remove_reference_t<Update>>) {
                if (auto status = detail::invokeChecked(update, game, dt); !status) return status;
            }
            return game.tick(dt);
        });
        if (!result) return fail(std::move(result).error());
        return {};
    });
}

}
