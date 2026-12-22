#pragma once

#include "PlayApi.hpp"
#include <SDL3/SDL_loadso.h>
#include <SDL3/SDL_error.h>
#include <filesystem>
#include <vector>
#include <memory>
#include <chrono>

namespace Editor {

class PlayModules {
    using Path = std::filesystem::path;
    struct Build {
        Path copy;
        std::filesystem::file_time_type stamp{};
        SDL_SharedObject* handle{};
        const PlayApi* api{};
        ~Build() {
            if (handle)
                SDL_UnloadObject(handle);
            std::error_code ec;
            if (!copy.empty())
                std::filesystem::remove(copy, ec);
        }
    };

    Path source_;
    std::vector<std::unique_ptr<Build>> builds_;

  public:
    PlayModules(Path directory, Path library) : source_(std::move(directory) / library) {}
#ifdef ALPHA_PLAY_LIBRARY
    explicit PlayModules(Path directory) : PlayModules(std::move(directory),ALPHA_PLAY_LIBRARY) {}
#endif

    Alpha::Engine::Result<const PlayApi*> load() {
        using Alpha::Engine::fail;
        namespace fs = std::filesystem;
        std::error_code ec;
        auto stamp = fs::last_write_time(source_, ec);
        if (ec)
            return fail(source_.string() + " - " + ec.message());
        if (!builds_.empty() && builds_.back()->stamp == stamp)
            return builds_.back()->api;
        auto build = std::make_unique<Build>();
        const auto token = std::chrono::steady_clock::now().time_since_epoch().count();
        auto copy = source_.parent_path() / ("play-" + std::to_string(token) + source_.extension().string());
        if (!fs::copy_file(source_, copy, ec))
            return fail("Cannot stage game module - " + ec.message());
        build->copy = copy;
        build->stamp = stamp;
        if (fs::last_write_time(source_, ec) != stamp || ec)
            return fail("Game build still in progress");
        const auto text = copy.u8string();
        build->handle = SDL_LoadObject(reinterpret_cast<const char*>(text.c_str()));
        if (!build->handle)
            return fail(SDL_GetError());
        auto entry = reinterpret_cast<Entry>(SDL_LoadFunction(build->handle, "alphaPlay"));
        if (!entry)
            return fail(SDL_GetError());
        auto* api = entry();
        if (!api || api->version != 8 || !api->describe || !api->validate || !api->current || !api->create ||
            !api->destroy || !api->start || !api->frame || !api->scene || !api->index || !api->object ||
            !api->view || !api->paint || !api->allow || !api->source || !api->preview)
            return fail("Incompatible game module");
        build->api = api;
        builds_.push_back(std::move(build));
        return api;
    }
};

}
