#pragma once

#include <Alpha/Contracts/Result.hpp>
#include <filesystem>
#include <memory>
#include <span>
#include <string_view>

namespace Editor {
class TerminalProcess {
    struct State;
    std::unique_ptr<State> state_;

public:
    TerminalProcess();
    ~TerminalProcess();

    Alpha::Engine::Status open(const std::filesystem::path& directory, int rows, int columns);
    void close();
    void resize(int rows, int columns);
    std::size_t read(std::span<char> buffer);
    std::size_t write(std::string_view input);
    bool running() const;
};
}
