#pragma once

#include <Alpha/Engine/Module.hpp>
#include <string>
#include <string_view>

inline Alpha::Engine::Windows windows(const Alpha::Engine::NativeContext& context) noexcept {
    return context.host.windows();
}

inline Alpha::Engine::Settings settings(const Alpha::Engine::NativeContext& context) noexcept {
    return context.host.settings();
}

inline Alpha::Engine::Shared shared(const Alpha::Engine::NativeContext& context) noexcept {
    return context.host.shared();
}

namespace Log {
void info(const Alpha::Engine::NativeContext& context, const std::string& message) noexcept;
}

namespace Application {
void requestQuit(const Alpha::Engine::NativeContext& context) noexcept;
bool isHeadless(const Alpha::Engine::NativeContext& context) noexcept;
}

namespace Window {
std::string title(const Alpha::Engine::NativeContext& context) noexcept;
std::uint32_t width(const Alpha::Engine::NativeContext& context) noexcept;
std::uint32_t height(const Alpha::Engine::NativeContext& context) noexcept;
}

namespace Jobs {
std::size_t workerCount(const Alpha::Engine::NativeContext& context) noexcept;
std::size_t workerIndex(const Alpha::Engine::NativeContext& context) noexcept;
}

namespace Scene {
bool load(const Alpha::Engine::NativeContext& context, std::string path) noexcept;
}
