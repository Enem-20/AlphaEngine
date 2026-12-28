#include <Alpha/Engine/System.hpp>
#include <SDL3/SDL.h>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace Alpha::Engine {

Result<std::filesystem::path> userConfigDirectory() {
#ifdef _WIN32
    if (auto* path = _wgetenv(L"APPDATA"); path && *path)
        return std::filesystem::path(path);
#else
    if (auto* path = std::getenv("XDG_CONFIG_HOME"); path && *path == '/')
        return std::filesystem::path(path);
    if (auto* home = std::getenv("HOME"); home && *home == '/')
        return std::filesystem::path(home) / ".config";
#endif
    return fail("Cannot locate the user configuration directory");
}

Result<std::filesystem::path> executableDirectory(const char*) {
    const auto* base = SDL_GetBasePath();

    if (!base)
        return fail(SDL_GetError());

    return std::filesystem::path(
        std::u8string(
            reinterpret_cast<const char8_t*>(base)
        )
    );
}

Status runProcess(
    std::span<const char* const> arguments,
    ProcessOutput output,
    void* context
) {
    if (arguments.empty())
        return fail("Process requires an executable");

    if (!arguments.front() || !*arguments.front())
        return fail("Process requires an executable");

    for (const auto* argument : arguments)
        if (!argument)
            return fail("Process arguments cannot contain null entries");

    std::vector<const char*> argv(
        arguments.begin(),
        arguments.end()
    );

    argv.push_back(nullptr);

    auto properties = SDL_CreateProperties();

    if (!properties)
        return fail(SDL_GetError());

    bool configured = SDL_SetPointerProperty(
        properties,
        SDL_PROP_PROCESS_CREATE_ARGS_POINTER,
        argv.data()
    );

    if (output)
        configured = configured &&
            SDL_SetNumberProperty(
                properties,
                SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,
                SDL_PROCESS_STDIO_APP
            ) &&
            SDL_SetBooleanProperty(
                properties,
                SDL_PROP_PROCESS_CREATE_STDERR_TO_STDOUT_BOOLEAN,
                true
            );

    if (!configured) {
        const auto error = std::string(SDL_GetError());
        SDL_DestroyProperties(properties);
        return fail(error);
    }

    auto* process = SDL_CreateProcessWithProperties(properties);

    SDL_DestroyProperties(properties);

    if (!process)
        return fail(SDL_GetError());

    int result = -1;

    if (!output) {
        const bool done = SDL_WaitProcess(
            process,
            true,
            &result
        );

        const auto error = done
            ? std::string{}
            : std::string(SDL_GetError());

        SDL_DestroyProcess(process);

        if (!done)
            return fail(error);

        if (result)
            return fail(
                "Process exited with code " +
                std::to_string(result)
            );

        return {};
    }

    auto* pipe = SDL_GetProcessOutput(process);

    if (!pipe) {
        const auto error = std::string(SDL_GetError());
        SDL_WaitProcess(process, true, &result);
        SDL_DestroyProcess(process);
        return fail(error);
    }

    char buffer[4096];
    bool done = false;

    while (pipe) {
        const auto read = SDL_ReadIO(
            pipe,
            buffer,
            sizeof(buffer)
        );

        if (read) {
            if (output)
                output(
                    context,
                    std::string_view(buffer, read)
                );

            continue;
        }

        if (SDL_GetIOStatus(pipe) != SDL_IO_STATUS_NOT_READY || done)
            break;

        done = SDL_WaitProcess(process, false, &result);

        if (!done)
            SDL_Delay(12);
    }

    if (!done)
        done = SDL_WaitProcess(process, true, &result);

    SDL_DestroyProcess(process);

    if (!done)
        return fail(SDL_GetError());

    if (result)
        return fail(
            "Process exited with code " +
            std::to_string(result)
        );

    return {};
}

DynamicLibrary::DynamicLibrary(DynamicLibrary&& other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

DynamicLibrary& DynamicLibrary::operator=(
    DynamicLibrary&& other
) noexcept {
    if (this == &other)
        return *this;

    if (handle_)
        SDL_UnloadObject(
            static_cast<SDL_SharedObject*>(handle_)
        );

    handle_ = std::exchange(other.handle_, nullptr);

    return *this;
}

DynamicLibrary::~DynamicLibrary() {
    if (handle_)
        SDL_UnloadObject(
            static_cast<SDL_SharedObject*>(handle_)
        );
}

Result<DynamicLibrary> DynamicLibrary::open(
    const std::filesystem::path& path
) {
    const auto utf8 = path.u8string();

    auto* handle = SDL_LoadObject(
        reinterpret_cast<const char*>(utf8.c_str())
    );

    if (!handle)
        return fail(SDL_GetError());

    return DynamicLibrary(handle);
}

Result<DynamicSymbol> DynamicLibrary::symbol(
    std::string_view name
) const {
    if (!handle_)
        return fail("Library is not open");

    if (name.empty() || name.contains('\0'))
        return fail("Invalid library symbol name");

    const std::string text(name);

    auto* value = SDL_LoadFunction(
        static_cast<SDL_SharedObject*>(handle_),
        text.c_str()
    );

    if (!value)
        return fail(SDL_GetError());

    return reinterpret_cast<DynamicSymbol>(value);
}

}
