#pragma once

#include "core/Published.hpp"
#include <Alpha/Contracts/Service.hpp>

namespace Alpha::Engine::detail {

class ModuleRegistry;

class ServiceRegistry {
    struct Entry {
        std::uint64_t moduleHash;
        std::string_view module;
        ServiceKey key;
        std::shared_ptr<const void> table;
    };
    using Index = std::vector<Entry>;
    Published<Index> current_;
    std::shared_ptr<const void> lookup(std::string_view module, const ServiceKey& key) const noexcept;
public:
    void publish(const ModuleRegistry& modules);
    void collect() { current_.collect(); }
    ServiceReader reader() noexcept;
};

}
