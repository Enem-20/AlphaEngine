#include "VulkanExtensionBuilder_p.hpp"

#include <algorithm>
#include <string_view>
#include <vulkan/vulkan_core.h>
#include <SDL3/SDL_vulkan.h>
#include <Alpha/MetaLogger/Chronicler.hpp>

namespace {
    template<class Property, class Enumerate>
    std::expected<std::vector<Property>, std::string> enumerate(Enumerate get, const char* operation) {
        std::vector<Property> properties;
        uint32_t count = 0;
        VkResult result;
        do {
            result = get(&count, nullptr);
            if (result != VK_SUCCESS || count == 0) break;
            properties.resize(count);
            result = get(&count, properties.data());
        } while (result == VK_INCOMPLETE);
        if (result != VK_SUCCESS)
            return std::unexpected(std::string(operation) + " failed: " + std::to_string(result));
        properties.resize(count);
        return properties;
    }
}

namespace Alpha {
    std::expected<std::vector<const char*>, std::string>
    VulkanResourceLoader::VulkanExtensionBuilder::collectInstanceExtensions(bool debug) const {
        uint32_t count = 0;
        const char* const* names = SDL_Vulkan_GetInstanceExtensions(&count);
        if (!names) return std::unexpected(std::string("SDL_Vulkan_GetInstanceExtensions: ") + SDL_GetError());
        std::vector<const char*> selected(names, names + count);

        auto available = enumerate<VkExtensionProperties>([](uint32_t* size, VkExtensionProperties* data) {
            return vkEnumerateInstanceExtensionProperties(nullptr, size, data);
        }, "vkEnumerateInstanceExtensionProperties");
        if (!available) return std::unexpected(available.error());

        auto selectIfAvailable = [&](const char* name) {
            const std::string_view wanted(name);
            if (!std::ranges::any_of(*available, [&](const auto& ext) { return ext.extensionName == wanted; }))
                return false;
            if (!std::ranges::contains(selected, wanted)) selected.push_back(name);
            return true;
        };
        selectIfAvailable(VK_KHR_DISPLAY_EXTENSION_NAME);
        selectIfAvailable(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
        selectIfAvailable(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        if (debug) {
            selectIfAvailable(VK_EXT_DEBUG_REPORT_EXTENSION_NAME);
            if (!selectIfAvailable(VK_EXT_DEBUG_UTILS_EXTENSION_NAME))
                return std::unexpected("Missing Vulkan extension: " VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
        }
        _logger.scribe("Available Vulkan instance extensions:");
        for (const auto& extension : *available) {
            std::string_view name = extension.extensionName;
            const char* suffix = std::ranges::contains(selected, name) ? " selected" : "";
            _logger.scribe("{}{}", std::source_location::current(), name, suffix);
        }
        return selected;
    }

    std::expected<std::vector<const char*>, std::string>
    VulkanResourceLoader::VulkanExtensionBuilder::collectInstanceLayers(bool debug) const {
        if (!debug) return std::vector<const char*>{};
        auto available = enumerate<VkLayerProperties>(vkEnumerateInstanceLayerProperties, "vkEnumerateInstanceLayerProperties");
        if (!available) return std::unexpected(available.error());
        constexpr const char* validation = "VK_LAYER_KHRONOS_validation";
        for (const auto& layer : *available) {
            if (std::string_view(layer.layerName) == validation) {
                _logger.scribe("{} selected", std::source_location::current(), layer.layerName);
                return std::vector<const char*>{validation};
            }
            _logger.scribe("{}: desc {}, version {}, impl {}", std::source_location::current(),
                          layer.layerName, layer.description, layer.specVersion, layer.implementationVersion);
        }
        return std::unexpected(std::string("Missing Vulkan layer: ") + validation);
    }
}
