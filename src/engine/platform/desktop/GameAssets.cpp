#include <Alpha/Engine/GameAssets.hpp>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <SDL3/SDL_error.h>
#include <string>

namespace Alpha::Engine {

bool GameAssets::discardReadBuffer() { return false; }

GameAssets::Mount GameAssets::mount(const char* archive, bool) {
    const char* base = SDL_GetBasePath();
    if (!base) return {0, SDL_GetError()};
    const bool absolute = *archive == '/' || *archive == '\\' || archive[1] == ':';
    const auto path = absolute ? std::string(archive) : std::string(base) + archive;
    auto* file = SDL_IOFromFile(path.c_str(), "rb");
    if (!file) return {0, SDL_GetError()};
    const auto bytes = SDL_GetIOSize(file);
    if (bytes <= 0 || bytes > 0x7fffffff) {
        SDL_CloseIO(file);
        return {0, "Invalid asset archive size"};
    }
    file_ = file;
    return {static_cast<unsigned>(bytes)};
}

bool GameAssets::fetch(unsigned first, unsigned count, unsigned char* out) {
    auto* file = static_cast<SDL_IOStream*>(file_);
    const auto offset = static_cast<Sint64>(first) * sectorBytes;
    const auto bytes = count * sectorBytes;
    return SDL_SeekIO(file, offset, SDL_IO_SEEK_SET) == offset &&
        SDL_ReadIO(file, out, bytes) == bytes;
}

void GameAssets::unmount() {
    SDL_CloseIO(static_cast<SDL_IOStream*>(file_));
    file_ = nullptr;
}

}
