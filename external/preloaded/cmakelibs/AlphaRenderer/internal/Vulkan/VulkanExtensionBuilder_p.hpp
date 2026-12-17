#ifndef C_VULKAN_EXTENSION_BUILDER_P_HPP
#define C_VULKAN_EXTENSION_BUILDER_P_HPP

#include "VulkanResourceLoader.hpp"
#include <vector>

namespace Alpha {
    class Chronicler;

    class VulkanResourceLoader::VulkanExtensionBuilder {
        Chronicler& _logger;
    public:
        explicit VulkanExtensionBuilder(Chronicler& logger) : _logger(logger) {}
        std::expected<std::vector<const char*>, std::string> collectInstanceExtensions(bool debug) const;
        std::expected<std::vector<const char*>, std::string> collectInstanceLayers(bool debug) const;
    };
}

#endif
