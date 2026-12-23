#pragma once
#include "EditorProject.hpp"

#include <Alpha/Engine/Game.hpp>
#include <SDL3/SDL.h>
#include <future>
#include "Output.hpp"

namespace Editor {
class Build {
    using Status = Alpha::Engine::Status;
    Output& output_;
    std::future<Status> pending_;
    bool game_{};

    Status run(const char** args) {
        auto props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
        auto* process = SDL_CreateProcessWithProperties(props);
        SDL_DestroyProperties(props);
        if (!process)
            return Alpha::Engine::fail(SDL_GetError());
        int result = -1;
        Output::Stream lines(output_, Output::Build);
        auto* pipe = SDL_GetProcessOutput(process);
        char buffer[4096];
        bool done = false;
        while (pipe) {
            auto count = SDL_ReadIO(pipe, buffer, sizeof(buffer));
            if (count) {
                lines.append(buffer, count);
                continue;
            }
            if (SDL_GetIOStatus(pipe) != SDL_IO_STATUS_NOT_READY || done)
                break;
            done = SDL_WaitProcess(process, false, &result);
            if (!done)
                SDL_Delay(12);
        }
        lines.finish();
        if (!done)
            SDL_WaitProcess(process, true, &result);
        SDL_DestroyProcess(process);
        if (result)
            return Alpha::Engine::fail("Build failed - see Output");
        return {};
    }

  public:
    explicit Build(Output& output) : output_(output) {}
    bool running() const { return pending_.valid(); }
    bool standalone() const { return game_; }
    Status start(bool game = false) {
        if (running())
            return Alpha::Engine::fail("Build in progress");
        game_ = game;
        const auto& project = Editor::project;
        output_.post(Output::Build, "Building " + (game ? project.name : project.target));
        pending_ = std::async(std::launch::async, [this, project, game]() -> Status {
            const auto root = project.root.string();
            const auto directory = (game ? project.root / "build/editor-game-release" : project.build).string();
            const auto* cmake = project.cmake.c_str();
            if (game) {
                const auto init = std::filesystem::path(project.sdk) / "lib/cmake/AlphaEngine/LocalSDK.cmake";
                std::error_code error;
                if (project.sdk.empty() || !std::filesystem::is_regular_file(init, error)) {
#if defined(_WIN32)
                    const char* preset = "windows";
#elif defined(__APPLE__)
                    const char* preset = "macos";
#else
                    const char* preset = "linux-release";
#endif
                    const char* workflow[]{cmake, "-E", "chdir", root.c_str(), cmake, "--workflow", "--preset", preset, nullptr};
                    return run(workflow);
                }
                const auto cache = init.string();
                const char* configure[]{cmake, "-S", root.c_str(), "-B", directory.c_str(), "-G", "Ninja",
                    "-C", cache.c_str(), "-DCMAKE_BUILD_TYPE=Release", "-DALPHA_EDITOR=OFF", nullptr};
                if (auto status = run(configure); !status)
                    return status;
            }
            const char* compile[]{cmake, "--build", directory.c_str(), "--target",
                game ? project.name.c_str() : project.target.c_str(), nullptr};
            auto status = run(compile);
            if (game && status)
                output_.post(Output::Build, "Game built in " + (std::filesystem::path(directory) / "bin").string());
            return status;
        });
        return {};
    }
    bool ready() {
        return running() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }
    Status finish() { return pending_.get(); }
};
}
