#include "ModuleRegistry.hpp"

namespace Alpha::Engine::detail {

Result<std::shared_ptr<Plugin>> ModuleLoader::builtin(ModuleEntry entry, ModuleApiEntry api) {
    auto candidate = std::shared_ptr<Plugin>(new (std::nothrow) Plugin(std::filesystem::path{}));
    if (!candidate) return fail("Cannot allocate module");
    auto description = candidate->library->validate(entry, api);
    if (!description) return std::unexpected(std::move(description).error());
    candidate->api = *description;
    return candidate;
}

#if ALPHA_DYNAMIC_MODULES
Result<std::shared_ptr<Plugin>> ModuleLoader::open(const fs::path& path, Stamp stamp) {
    auto candidate = std::shared_ptr<Plugin>(new (std::nothrow) Plugin(path));
    if (!candidate) return fail("Cannot allocate module");
    if (auto status = candidate->library->open(path, stamp); !status) return std::unexpected(std::move(status).error());
    auto description = candidate->library->descriptor();
    if (!description) return std::unexpected(std::move(description).error());
    candidate->api = *description;
    return candidate;
}
#endif

}
