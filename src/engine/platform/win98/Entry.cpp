#include <Alpha/Engine/Win98.hpp>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace {
Alpha::Engine::Win98::Mode mode() noexcept {
    using Alpha::Engine::Win98::Mode;
    const char* arg = GetCommandLineA();
    bool quote{};
    while (*arg && (quote || (*arg != ' ' && *arg != '\t'))) {
        if (*arg == '"') quote = !quote;
        ++arg;
    }
    while (*arg == ' ' || *arg == '\t') ++arg;
    if (lstrcmpA(arg, "--self-test") == 0) return Mode::selfTest;
    if (lstrcmpA(arg, "--smoke") == 0) return Mode::smoke;
    return Mode::play;
}
}

extern "C" [[noreturn]] void alphaWin98Entry() {
    ExitProcess(Alpha::Engine::Win98::application(mode()));
}
