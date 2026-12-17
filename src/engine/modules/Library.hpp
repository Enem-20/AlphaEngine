#pragma once

#include <Alpha/Engine/Module.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <filesystem>
#include <optional>

namespace Alpha::Engine::detail {
namespace fs = std::filesystem;

struct Stamp {
    fs::file_time_type modified;
    std::uintmax_t size;
    bool operator==(const Stamp&) const = default;
};

Result<Stamp> stamp(const fs::path& path);
bool isPluginFile(const fs::path& path);

class Library {
public:
    Library() = default;
#if ALPHA_DYNAMIC_MODULES
    Status open(const fs::path& source, Stamp expected);
    ~Library();
    Result<const Module*> descriptor();
#endif
    Library(const Library&) = delete;
    Library& operator=(const Library&) = delete;

    Result<const Module*> validate(ModuleEntry, ModuleApiEntry);
private:
#if ALPHA_DYNAMIC_MODULES
    fs::path shadow_;
    void* handle_{};
#endif
    Module resolvedModule_{};
};

}
