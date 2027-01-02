#pragma once
#include "ToolProcess.hpp"
#include <chrono>
#include <filesystem>
#include <stop_token>

namespace Editor {
inline Alpha::Engine::Status runProjectCTest(const std::filesystem::path& cmake,
                                              const std::filesystem::path& build,
                                              std::stop_token stop, std::string& output) {
    auto executable = cmake.parent_path() / "ctest";
    executable += cmake.extension();
    auto utf8 = [](const std::filesystem::path& path) {
        auto bytes = path.u8string();
        return std::string(bytes.begin(),bytes.end());
    };
    std::vector<std::string> args{utf8(executable), "--test-dir", utf8(build), "--output-on-failure",
                                  "--no-tests=error", "--timeout", "150"};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::minutes(10);
    auto cancelled = [&] { return stop.stop_requested() || std::chrono::steady_clock::now() >= deadline; };
    auto s = ToolProcess{}.run(args, output, cancelled, "CTest", false, 256 * 1024);
    if (!s && cancelled()) return Alpha::Engine::fail(stop.stop_requested() ? "Cancelled" : "CTest timed out");
    return s;
}
}
