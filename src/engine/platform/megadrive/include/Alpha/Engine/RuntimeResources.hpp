#pragma once
#include <Alpha/Engine/Shared.hpp>

namespace Alpha::Engine {
namespace detail {
struct RomAsset {
    const char* name{};
    const void* data{};
    unsigned size{};
};
struct SceneResources {
    const RomAsset* assets{};
    unsigned count{};
    unsigned revision{1};
};
}

namespace gameplay {
class RuntimeResources {
    detail::SceneResources* catalog_{};
public:
    RuntimeResources() = default;
    template<class Jobs> RuntimeResources(detail::SceneResources& catalog, Jobs&) : catalog_(&catalog) {}
    unsigned revision() const { return catalog_ ? catalog_->revision : 0; }
    [[nodiscard]] Result<detail::SharedKey> loadResource(const char* name) const {
        if (!catalog_ || !name || !*name) return fail("Invalid ROM resource");
        const detail::SharedKey key{name};
        for (unsigned i = 0; i < catalog_->count; ++i) {
            const auto& item = catalog_->assets[i];
            if (key == item.name && item.data)
                return detail::SharedKey(static_cast<const char*>(item.data), item.size);
        }
        return fail("Unknown ROM resource");
    }
    Status invalidateResource(const char* name) {
        if (auto result = loadResource(name); !result) return fail(result.error());
        ++catalog_->revision;
        return {};
    }
};
}
using gameplay::RuntimeResources;
using RomAsset = detail::RomAsset;
}
