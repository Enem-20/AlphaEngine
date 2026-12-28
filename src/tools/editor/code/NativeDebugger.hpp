#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Contracts/Graphics.hpp>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Editor {
struct DebugLaunch {
    Alpha::Engine::GraphicsBackend backend{Alpha::Engine::GraphicsBackend::OpenGL};
    bool embedded{true};
};

class NativeDebugger {
    struct State;
    std::unique_ptr<State> state_;

  public:
    struct Breakpoint {
        std::filesystem::path file;
        int line{};
        bool operator==(const Breakpoint&) const = default;
    };
    struct Frame {
        int level{};
        std::string function;
        std::filesystem::path file;
        int line{};
    };
    struct Variable {
        std::string name, value;
    };

    NativeDebugger();
    ~NativeDebugger();
    Alpha::Engine::Status start(const std::filesystem::path& executable, const std::filesystem::path& directory,
                                std::span<const Breakpoint> points = {}, const std::filesystem::path& session = {},
                                DebugLaunch launch = {});
    Alpha::Engine::Status breakpoints(std::span<const Breakpoint> points);
    void poll();
    void stop();
    void pause();
    void resume();
    void stepIn();
    void stepOver();
    void stepOut();
    void selectFrame(int level);
    bool active() const;
    bool paused() const;
    bool running() const;
    int selectedFrame() const;
    unsigned stopRevision() const;
    const std::vector<Frame>& frames() const;
    const std::vector<Variable>& locals() const;
    const std::string& status() const;
    std::string takeOutput();
};
}
