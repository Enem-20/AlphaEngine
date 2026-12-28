#pragma once

#include <filesystem>
#include <string>

namespace Editor {
struct DebugBreakpoint {
    std::filesystem::path file;
    int line{};
    auto operator<=>(const DebugBreakpoint&) const = default;
};

struct DebugFrame {
    int level{};
    std::string function;
    std::filesystem::path file;
    int line{};
};

struct DebugVariable {
    std::string name, value;
};
}
