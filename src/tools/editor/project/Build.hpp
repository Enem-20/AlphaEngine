#pragma once
#include "EditorProject.hpp"

#include <Alpha/Engine/Game.hpp>
#include <Alpha/Engine/System.hpp>
#include <future>
#include "Output.hpp"

namespace Editor {
class Build {
    using Status = Alpha::Engine::Status;
    Output& output_;
    std::future<Status> pending_;
    enum class Target { Module, Game, Assets };
    Target target_{Target::Module};

    static void collectOutput(void* context, std::string_view text) {
        static_cast<Output::Stream*>(context)->append(text.data(), text.size());
    }
    Status run(const char* const* args) {
        std::size_t count{};
        while (args[count]) ++count;
        Output::Stream lines(output_, Output::Build);
        auto status = Alpha::Engine::runProcess(
            std::span<const char* const>(args, count), collectOutput, &lines);
        lines.finish();
        return status;
    }

    Status launch(Target target) {
        if (running()) return Alpha::Engine::fail("Build in progress");
        target_ = target;
        const auto& project = Editor::project;
        auto name = target == Target::Game ? project.name : project.target;
        if (target == Target::Assets) name += "Assets";
        else output_.post(Output::Build, "Building " + name);
        pending_ = std::async(std::launch::async, [this, project, target, name = std::move(name)]() -> Status {
            const bool game = target == Target::Game;
            const auto root = project.root.string();
            const auto directory = (game ? project.root / "build/editor-game-release" : project.build).string();
            const auto* cmake = project.cmake.c_str();
            if (game) {
                const auto init = std::filesystem::path(project.sdk) / "lib/cmake/AlphaEngine/LocalSDK.cmake";
                std::error_code error;
                if (project.sdk.empty() || !std::filesystem::is_regular_file(init, error)) {
#if defined(_WIN32)
                    const char* preset = "windows";
#elif defined(__APPLE__)
                    const char* preset = "macos";
#else
                    const char* preset = "linux-release";
#endif
                    const char* workflow[]{cmake, "-E", "chdir", root.c_str(), cmake, "--workflow", "--preset", preset, nullptr};
                    return run(workflow);
                }
                const auto cache = init.string();
                const char* configure[]{cmake, "-S", root.c_str(), "-B", directory.c_str(), "-G", "Ninja",
                    "-C", cache.c_str(), "-DCMAKE_BUILD_TYPE=Release", "-DALPHA_EDITOR=OFF", nullptr};
                if (auto status = run(configure); !status)
                    return status;
            }
            const char* compile[]{cmake, "--build", directory.c_str(), "--target",
                name.c_str(), nullptr};
            auto status = run(compile);
            if (game && status)
                output_.post(Output::Build, "Game built in " + (std::filesystem::path(directory) / "bin").string());
            return status;
        });
        return {};
    }

  public:
    explicit Build(Output& output) : output_(output) {}
    bool running() const { return pending_.valid(); }
    bool assetsOnly() const { return target_ == Target::Assets; }
    bool standalone() const { return target_ == Target::Game; }
    Status reloadAssets() { return launch(Target::Assets); }
    Status start(bool game = false) { return launch(game ? Target::Game : Target::Module); }
    bool ready() {
        return running() && pending_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    }
    Status finish() { return pending_.get(); }
};
}
