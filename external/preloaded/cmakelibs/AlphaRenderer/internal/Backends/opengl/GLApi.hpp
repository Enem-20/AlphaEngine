#pragma once

#include <Alpha/Contracts/Graphics.hpp>
#define SDL_MAIN_HANDLED
#define SDL_OPENGL_1_FUNCTION_TYPEDEFS
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_video.h>
#include <string>
#include <type_traits>
#include <utility>

namespace Alpha::Engine::Render::GL {

inline Status require(bool ok, const char* operation) {
    if (!ok) return fail(std::string(operation) + ": " + SDL_GetError());
    return {};
}

template<class T>
Status load(T& function, const char* name) {
    function = reinterpret_cast<T>(SDL_GL_GetProcAddress(name));
    return require(function != nullptr, name);
}

template<class T, class... Args>
Result<std::invoke_result_t<T, Args...>> call(const char* name, Args... args) {
    T function{};
    if (auto status = load(function, name); !status)
        return std::unexpected(std::move(status).error());
    if constexpr (std::is_void_v<std::invoke_result_t<T, Args...>>) {
        function(args...);
        return {};
    } else {
        return function(args...);
    }
}

struct Profile {
    GraphicsBackend backend;
    int major, minor;
    bool core;
    const char* glsl;
};

}
