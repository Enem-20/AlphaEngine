#include "core/World.hpp"
#include "core/WorldOperations.hpp"
#include <Alpha/Engine/detail/ModuleService.hpp>

namespace Alpha::Engine {

Status detail::ModuleService::requireOwner() const {
    if (!world_) return fail("Device is not open");
    return world_->access.requireIdle();
}

Status detail::ModuleService::loadBuiltin(ModuleEntry entry, ModuleApiEntry api) {
    if (auto status = requireOwner(); !status) return status;
    return world_->reloader.builtin(entry, api);
}

Status detail::ModuleService::loadModule([[maybe_unused]] const std::filesystem::path& path) {
#if ALPHA_DYNAMIC_MODULES
    if (auto status = requireOwner(); !status) return status;
    auto absolute = detail::absolutePath(path);
    if (!absolute) return std::unexpected(std::move(absolute).error());
    auto stamp = detail::stamp(*absolute);
    if (!stamp) return std::unexpected(std::move(stamp).error());
    return world_->reloader.load(*absolute, *stamp);
#else
    return fail("Dynamic modules disabled in this build");
#endif
}

Result<bool> detail::ModuleService::hasModule(std::string_view name) const {
    if (!world_) return fail("Device is not open");
    if (auto status = world_->requireOwner(); !status)
        return std::unexpected(std::move(status).error());
    return world_->modules.entries().contains(name);
}

std::uint64_t detail::ModuleService::shaderRevision() const noexcept {
    return world_ ? world_->resources.revision() : 0;
}

Status detail::ModuleService::validateSpriteShader(const Material& material) const {
    if (!world_) return fail("Device is not open");
    if (auto status = world_->requireOwner(); !status) return status;
    for (const auto& [_, plugin] : world_->modules.entries()) {
        if (const auto* provider = plugin->api->service<SpriteShaderProvider>())
            return provider->validate(plugin->state, material);
    }
    return fail("Sprite shader validation unavailable");
}

Status detail::ModuleService::unloadModule(std::string_view name) {
    if (auto status = requireOwner(); !status) return status;
    return world_->reloader.unload(name);
}

Status detail::ModuleService::enableLuaHints(const std::filesystem::path& path) {
    if (auto status = requireOwner(); !status) return status;
    world_->bindings.luaHints = path;
    world_->bindings.syncLuaHints();
    return {};
}

Status detail::ModuleService::watchDirectory([[maybe_unused]] const std::filesystem::path& directory) {
#if ALPHA_WATCH_MODULES
    if (auto status = requireOwner(); !status) return status;
    auto absolute = detail::absolutePath(directory);
    if (!absolute) return std::unexpected(std::move(absolute).error());
    std::error_code ec;
    if (!std::filesystem::is_directory(*absolute, ec))
        return fail("Module directory unavailable: " + detail::utf8(*absolute));
    world_->watcher.watch(std::move(*absolute));
    return world_->reloader.poll(true, true);
#else
    return fail("Module watching disabled in this build");
#endif
}

}
