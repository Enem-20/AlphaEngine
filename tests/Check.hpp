#pragma once

#if defined(__cpp_exceptions) || defined(__EXCEPTIONS) || defined(_CPPUNWIND)
#  error AlphaEngine tests must be built without exception handling
#endif

#include <cstdio>
#include <cstdlib>
#include <expected>
#include <string>
#include <type_traits>
#include <utility>

namespace test {
[[noreturn]] inline void failed(const char* expr, const char* file, int line, const char* reason = "") {
#if ALPHA_PS1
    std::printf("%s:%d: %s %s\n", file, line, expr, reason);
#else
    std::fprintf(stderr, "%s:%d: %s %s\n", file, line, expr, reason);
#endif
    std::abort();
}

template<class T>
T must(std::expected<T, std::string> result, const char* expr, const char* file, int line) {
    if (!result) failed(expr, file, line, result.error().c_str());
    if constexpr (!std::is_void_v<T>) return *std::move(result);
}
}

#define CHECK(...) do { if (!(__VA_ARGS__)) test::failed(#__VA_ARGS__, __FILE__, __LINE__); } while (false)
#define MUST(...) test::must((__VA_ARGS__), #__VA_ARGS__, __FILE__, __LINE__)
#define CHECK_ERROR(...) CHECK(!(__VA_ARGS__).has_value())

namespace test {
inline void edited([[maybe_unused]] auto& game, [[maybe_unused]] const std::string& path) {
#ifdef ALPHA_TEST_MANUAL_RESOURCES
    MUST(game.invalidateResource(path));
#endif
}
#ifdef ALPHA_TEST_MANUAL_MODULES
inline constexpr bool automaticModules = false;
#else
inline constexpr bool automaticModules = true;
#endif
}
