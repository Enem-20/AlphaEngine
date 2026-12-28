#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace Editor {
enum class LspLaunch { Default, PreferJemalloc };

class LspTransport {
    struct State;
    std::unique_ptr<State> state_;

  public:
    using Prepare = std::function<std::jthread(std::vector<std::string>&, const std::atomic_bool&)>;
    using Receive = std::function<bool(std::string)>;
    static constexpr std::size_t maxQueued = 32 * 1024 * 1024;
    static constexpr std::size_t maxMessages = 512;

    LspTransport();
    LspTransport(const LspTransport&) = delete;
    LspTransport& operator=(const LspTransport&) = delete;
    ~LspTransport();

    bool start(const std::filesystem::path& executable, const std::vector<std::string>& arguments,
               const std::filesystem::path& cwd, LspLaunch launch = LspLaunch::Default, Prepare prepare = {},
               Receive receive = {});
    bool send(std::string json);
    bool poll(std::string& json);
    bool running() const;
    bool optimized() const;
    std::string error() const;
    void stop();
};
}
