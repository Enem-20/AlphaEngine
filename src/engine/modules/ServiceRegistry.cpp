#include "ModuleRegistry.hpp"
#include "ServiceRegistry.hpp"

namespace Alpha::Engine::detail {

void ServiceRegistry::publish(const ModuleRegistry& modules) {
    Index next;
    for (const auto& [_, plugin] : modules.entries()) {
        const auto name = std::string_view(plugin->api->name);
        for (const auto& service : plugin->api->services)
            next.push_back({serviceHash(name), name, service.key, {plugin->library, service.table}});
    }
    std::ranges::sort(next, {}, [](const Entry& entry) { return std::pair{entry.key.id, entry.moduleHash}; });
    current_.publish(std::move(next));
}

std::shared_ptr<const void> ServiceRegistry::lookup(std::string_view module, const ServiceKey& key) const noexcept {
    const auto entries = current_.read();
    static thread_local std::size_t last{};
    const auto matches = [&](const Entry& entry) { return entry.key == key && entry.module == module; };
    if (last < entries->size() && matches((*entries)[last])) return (*entries)[last].table;

    const auto order = [](const Entry& entry) { return std::pair{entry.key.id, entry.moduleHash}; };
    const auto target = std::pair{key.id, serviceHash(module)};
    auto it = std::ranges::lower_bound(*entries, target, {}, order);
    for (; it != entries->end() && order(*it) == target; ++it) {
        if (!matches(*it)) continue;
        last = static_cast<std::size_t>(it - entries->begin());
        return it->table;
    }
    return {};
}

ServiceReader ServiceRegistry::reader() noexcept {
    return {this, [](void* context, std::string_view module, const ServiceKey& key) noexcept {
        return static_cast<ServiceRegistry*>(context)->lookup(module, key);
    }};
}

}
