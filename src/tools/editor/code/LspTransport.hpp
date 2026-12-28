#pragma once

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Editor {
enum class LspLaunch { Default, PreferJemalloc };

class LspTransport {
    struct State;
    std::unique_ptr<State> state_;

  public:
    LspTransport();
    LspTransport(const LspTransport&) = delete;
    LspTransport& operator=(const LspTransport&) = delete;
    ~LspTransport();

    bool start(const std::filesystem::path& executable, const std::vector<std::string>& arguments,
               const std::filesystem::path& cwd, LspLaunch launch = LspLaunch::Default);
    bool send(std::string json);
    bool poll(std::string& json);
    bool running() const;
    bool optimized() const;
    std::string error() const;
    void stop();
};
}
