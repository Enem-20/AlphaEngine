#pragma once

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Editor {
class ReflectionCheck {
    struct State;
    std::unique_ptr<State> state_;

  public:
    struct Issue {
        unsigned line{}, column{};
        bool warning{};
        std::string message;
    };
    struct Result {
        std::filesystem::path file;
        unsigned revision{};
        std::vector<Issue> issues;
        std::string error;
    };
    ReflectionCheck();
    explicit ReflectionCheck(std::filesystem::path compiler);
    ~ReflectionCheck();
    static bool uses(std::string_view text);
    void request(const std::filesystem::path& build, const std::filesystem::path& file, std::string_view text,
                 unsigned revision);
    void cancel();
    std::optional<Result> poll();
};
}
