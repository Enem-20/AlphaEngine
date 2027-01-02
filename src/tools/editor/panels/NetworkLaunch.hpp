#pragma once
#include <Alpha/Engine/NetworkProfile.hpp>
#include <filesystem>
#include <memory>
#include <string>

namespace Editor {
// One owned local session. The renderer and server are separate processes.
class NetworkLaunch {
    struct Session;
    std::unique_ptr<Session> session_;

public:
    struct State {
        bool running{};
        std::string message;
        Alpha::Engine::Net::Profile profile;
    };
    NetworkLaunch();
    ~NetworkLaunch();
    void start(const std::filesystem::path& executable, unsigned count, bool bots, Alpha::Engine::Net::Simulation link,
               bool supplyKeys = false);
    void stop();
    void poll(State& result) const;
    bool started() const { return bool(session_); }
};
} // namespace Editor
