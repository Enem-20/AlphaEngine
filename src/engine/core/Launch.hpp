#pragma once

#include <Alpha/Engine/Game.hpp>
#include <bit>
#include <charconv>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace Alpha::Engine::Game {

struct Launch {
    Config config;
    unsigned frames{};
    const char* name{};
};

[[nodiscard]] inline Result<int> positiveCount(std::string_view text, std::string_view flag) {
    int value{};
    if (!text.empty()) {
        const auto* end = text.data() + text.size();
        const auto [pos, error] = std::from_chars(text.data(), end, value);
        if (error == std::errc{} && pos == end && value > 0) return value;
    }
    return fail(std::string(flag) + " requires a positive integer");
}

struct StandardOptions {
    [[nodiscard]] Status operator()(std::string_view flag, int&, int, char**) const {
        return fail("Unknown option " + std::string(flag));
    }
};

template<class Options = StandardOptions>
[[nodiscard]] Result<Launch> parseLaunch(int argc, char** argv, const char* name, Options&& option = {}) {
    std::filesystem::path settings;
    std::optional<GraphicsOptions> graphics;
    std::optional<PresentMode> presentation;
    std::optional<unsigned> maxFps;
    unsigned workers{}, msaa{}, frames{};
    bool headless = !hasRenderer;
    for (int i = 1; i < argc; ++i) {
        const std::string_view flag = argv[i];
        if (flag == "--headless") {
            headless = true;
            continue;
        }
        const std::string_view value = i + 1 < argc ? argv[i + 1] : "";
        if (flag == "--settings") {
            if (value.empty() || value.starts_with("--")) return fail("--settings requires a file");
            settings = argv[i + 1];
        } else if (flag == "--renderer") {
            auto parsed = parseGraphics(value);
            if (!parsed) return fail(std::move(parsed).error());
            graphics = *parsed;
        } else if (flag == "--present-mode") {
            auto parsed = parsePresentMode(value);
            if (!parsed) return fail(std::move(parsed).error());
            presentation = *parsed;
        } else if (flag == "--max-fps" && value == "0") {
            maxFps = 0;
        } else if (flag == "--workers" || flag == "--frames" || flag == "--msaa" || flag == "--max-fps") {
            auto count = positiveCount(value, flag);
            if (!count) return fail(std::move(count).error());
            if (flag == "--workers") workers = *count;
            else if (flag == "--frames") frames = *count;
            else if (flag == "--max-fps") maxFps = *count;
            else {
                msaa = *count;
                if (msaa > 64 || !std::has_single_bit(msaa))
                    return fail("--msaa expects 1, 2, 4, 8, 16, 32 or 64");
            }
        } else {
            if (auto status = option(flag, i, argc, argv); !status) return fail(std::move(status).error());
            continue;
        }
        ++i;
    }
    auto config = configuration(argc ? argv[0] : nullptr, settings);
    if (!config) return fail(std::move(config).error());
    config->headless = config->headless || headless;
    if (graphics) config->graphics = *graphics;
    if (presentation) config->presentMode = *presentation;
    if (maxFps) config->maxFps = *maxFps;
    if (workers) config->workers = workers;
    if (msaa) config->msaaSamples = msaa;
    return Launch{std::move(*config), frames, name};
}

}
