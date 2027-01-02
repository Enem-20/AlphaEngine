#pragma once
#include <Alpha/Engine/NetworkProfile.hpp>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

namespace Editor {
// Owns the whole session, including every local player window.
class NetworkLaunch {
    struct Session;
    struct Request;
    std::unique_ptr<Session> session_;
    void launch(Request request);

public:
    enum class Mode { Project, Peer, Local, Sample };
    enum class Devices { KeyboardPad, Pads, Split };
    struct State {
        bool running{};
        std::string message;
        Alpha::Engine::Net::Profile profile;
    };
    NetworkLaunch();
    ~NetworkLaunch();
    void start(const std::filesystem::path& executable, unsigned count, bool bots, Alpha::Engine::Net::Simulation link,
               bool supplyKeys = false);
    void startProject(const std::filesystem::path& server, const std::filesystem::path& root,
                      const std::filesystem::path& module, std::string_view scene, unsigned players, bool bots,
                      Alpha::Engine::Net::Simulation link, Mode mode = Mode::Project, Devices devices = Devices::KeyboardPad);
    void stop();
    void poll(State& result) const;
    bool started() const { return bool(session_); }
};
} // namespace Editor
