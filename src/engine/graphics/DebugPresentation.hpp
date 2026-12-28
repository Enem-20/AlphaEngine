#pragma once

#include <Alpha/Engine/Authoring/DebugStream.hpp>
#include <Alpha/Engine/detail/DesktopHost.hpp>
#include <algorithm>
#include <cstdlib>

namespace Alpha::Engine::detail {
inline Status configureDebugPresentation(Config& options) {
    using Stream = Authoring::DebugStream;
    if (const auto* api = std::getenv("ALPHA_DEBUG_BACKEND"); api && *api) {
        auto graphics = parseGraphics(api);
        if (!graphics) return fail(graphics.error());
        options.graphics.backend = graphics->backend;
    }
    if (Stream::location().empty()) return {};
    options.headless = false;
    options.fullscreen = false;
    if (!options.maxFps || options.maxFps > 60) options.maxFps = 60;
    if (options.width > Stream::maxWidth || options.height > Stream::maxHeight) {
        const auto scale = std::min(double(Stream::maxWidth) / std::max(options.width, 1u),
                                    double(Stream::maxHeight) / std::max(options.height, 1u));
        options.width = std::max(1u, unsigned(options.width * scale));
        options.height = std::max(1u, unsigned(options.height * scale));
    }
    return {};
}
}
