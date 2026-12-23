#pragma once

#include <Alpha/Engine/Export.hpp>
#include <Alpha/Contracts/Result.hpp>
#include <Alpha/Engine/detail/ModuleEntry.hpp>
#include <filesystem>
#include <string_view>

namespace Alpha::Engine { struct Material; }

namespace Alpha::Engine::detail {

struct World;

class ALPHA_API ModuleService final {
    World* world_{};
    [[nodiscard]] Status requireOwner() const;

public:
    ModuleService() noexcept = default;
    explicit ModuleService(World& world) noexcept : world_(&world) {}

    [[nodiscard]] Status loadModule(const std::filesystem::path& path);
    [[nodiscard]] Status loadBuiltin(ModuleEntry entry, ModuleApiEntry api = nullptr);
    [[nodiscard]] Result<bool> hasModule(std::string_view name) const;
    [[nodiscard]] std::uint64_t shaderRevision() const noexcept;
    [[nodiscard]] Status validateSpriteShader(const Material& material) const;
    [[nodiscard]] Status unloadModule(std::string_view name);
    [[nodiscard]] Status enableLuaHints(const std::filesystem::path& path);
    [[nodiscard]] Status watchDirectory(const std::filesystem::path& directory);
};

}
