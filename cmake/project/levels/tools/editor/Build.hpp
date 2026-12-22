#pragma once

#include <Alpha/Engine/Game.hpp>
#include <SDL3/SDL.h>
#include <future>
#include "Output.hpp"

namespace Editor {
class Build {
    using Status = Alpha::Engine::Status;
    Output& output_;
    std::future<Status> pending_;

  public:
    explicit Build(Output& output) : output_(output) {}
    bool running() const { return pending_.valid(); }
    Status start() {
        if (running())
            return Alpha::Engine::fail("Build in progress");
        const char* args[]{ALPHA_CMAKE, "--build", ALPHA_EDITOR_BUILD, "--target", ALPHA_GAME_NAME "Play",
                           nullptr};
        auto props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, args);
        SDL_SetNumberProperty(props, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER, SDL_PROCESS_STDIO_APP);
        SDL_SetBooleanProperty(props, SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN, true);
        auto* process = SDL_CreateProcessWithProperties(props);
        SDL_DestroyProperties(props);
        if (!process)
            return Alpha::Engine::fail(SDL_GetError());
        output_.post(Output::Build, "Building " ALPHA_GAME_NAME "Play");
        pending_ = std::async(std::launch::async, [this, process]() -> Status {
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
        });
        return {};
    }
    bool ready() {
        return running() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }
    Status finish() { return pending_.get(); }
};
}
