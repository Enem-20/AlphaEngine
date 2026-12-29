#pragma once

#include <Alpha/Engine/System.hpp>
#include <filesystem>
#include <string_view>

namespace Editor {
struct ProjectLocation {
    using Path = std::filesystem::path;
    static constexpr auto marker = "game.features.cmake";

    static bool containsProject(const Path& folder) {
        std::error_code ec;
        return std::filesystem::is_regular_file(folder / marker, ec);
    }

    static Path root(const Path& folder) {
        std::error_code ec;
        auto result = std::filesystem::canonical(folder, ec);
        if (ec || !containsProject(result)) return {};
        return result;
    }

    // Consume just the positional project, keeping all game launch flags intact.
    // An empty successful result requests the launcher. An invalid explicit path is an error.
    static Alpha::Engine::Result<Path> requested(int& argc, char** argv, const Path& cwd = ".") {
        const bool named = argc > 1 && std::string_view(argv[1]) == "--project";
        const int index = named ? 2 : 1;
        if (argc <= index || argv[index][0] == '-') {
            if (named) return Alpha::Engine::fail("--project requires a directory");
            return root(cwd);
        }
        auto result = root(argv[index]);
        if (result.empty())
            return Alpha::Engine::fail("Expected an AlphaEngine project containing game.features.cmake");
        argc -= index;
        for (int j = 1; j <= argc; ++j)
            argv[j] = argv[j + index];
        return result;
    }
};
} // namespace Editor
