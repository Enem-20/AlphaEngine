#pragma once

#include <Alpha/Engine/Shared.hpp>
#include <Alpha/Engine/detail/ModuleEntry.hpp>
#if __has_include(<filesystem>)
#include <filesystem>
#endif

namespace Alpha::Engine::detail {

class StaticModules final {
#if __has_include(<filesystem>)
    using Path = std::filesystem::path;
#else
    using Path = const char*;
#endif
    bool open_{};
    bool lua_{};

public:
    StaticModules() noexcept = default;
    explicit StaticModules(bool lua) noexcept : open_(true), lua_(lua) {}

    [[nodiscard]] Result<bool> hasModule(SharedKey name) const {
        if (!open_) return fail("Device is not open");
        return name == "AlphaRenderer" || name == "AlphaAudio" || (lua_ && name == "AlphaPortableLua");
    }
    [[nodiscard]] Status loadModule(const Path&) const {
        return fail("Dynamic modules disabled in this build");
    }
    [[nodiscard]] Status loadBuiltin(ModuleEntry, ModuleApiEntry = nullptr) const {
        return fail("PlayStation modules are selected at link time");
    }
    [[nodiscard]] Status unloadModule(SharedKey) const {
        return fail("Cannot unload a statically linked PlayStation module");
    }
    [[nodiscard]] Status enableLuaHints(const Path&) const {
        return fail("Generate Lua hints on the development host");
    }
    [[nodiscard]] Status watchDirectory(const Path&) const {
        return fail("Module watching disabled in this build");
    }
};

}
