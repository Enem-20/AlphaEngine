#pragma once

#include <Alpha/Engine/Export.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <filesystem>
#include <span>
#include <string_view>

namespace Alpha::Engine {
using ProcessOutput = void (*)(void*, std::string_view);
using DynamicSymbol = void (*)();

[[nodiscard]] ALPHA_API Status runProcess(std::span<const char* const> arguments,
                                         ProcessOutput output = nullptr, void* context = nullptr);
[[nodiscard]] ALPHA_API Result<std::filesystem::path> executableDirectory(const char* argv0);
[[nodiscard]] ALPHA_API Result<std::filesystem::path> userConfigDirectory();

class ALPHA_API DynamicLibrary {
    void* handle_{};
    explicit DynamicLibrary(void* handle) noexcept : handle_(handle) {}

  public:
    DynamicLibrary() = default;
    DynamicLibrary(DynamicLibrary&& other) noexcept;
    DynamicLibrary& operator=(DynamicLibrary&& other) noexcept;
    ~DynamicLibrary();
    DynamicLibrary(const DynamicLibrary&) = delete;
    DynamicLibrary& operator=(const DynamicLibrary&) = delete;

    [[nodiscard]] static Result<DynamicLibrary> open(const std::filesystem::path& path);
    [[nodiscard]] Result<DynamicSymbol> symbol(std::string_view name) const;
};
}
