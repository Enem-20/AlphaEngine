#ifndef C_VULKAN_RESOURCE_LOADER_HPP
#define C_VULKAN_RESOURCE_LOADER_HPP

#include <expected>
#include <string>

namespace Alpha {
    class DependencyResolver;

    class VulkanResourceLoader {
        class VulkanExtensionBuilder;
    public:
        static std::expected<void, std::string> loadInstance(DependencyResolver& resolver, bool debug = false);
    };
}

#endif
