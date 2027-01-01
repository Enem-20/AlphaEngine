#include "VulkanResourceLoader.hpp"

#include <algorithm>
#include <memory>
#include <vulkan/vulkan_core.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_vulkan.h>
#include <Alpha/MetaLogger/Chronicler.hpp>

#include "../Logger.hpp"
#include <Alpha/ResolverCore/ResolverCore.hpp>
#include "VulkanExtensionBuilder_p.hpp"

namespace {
    struct InstanceResources {
        bool videoInitialized = false;
        bool libraryLoaded = false;
        VkInstance instance = VK_NULL_HANDLE;
        VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
        PFN_vkDestroyDebugUtilsMessengerEXT destroyMessenger = nullptr;

        ~InstanceResources() {
            if (messenger) destroyMessenger(instance, messenger, nullptr);
            if (instance) vkDestroyInstance(instance, nullptr);
            if (libraryLoaded) SDL_Vulkan_UnloadLibrary();
            if (videoInitialized) SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    };

    VKAPI_ATTR VkBool32 VKAPI_CALL debugCallback(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
        VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
        auto* logger = static_cast<Alpha::Chronicler*>(user);
        if (severity == VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
            logger->lament("{}", std::source_location::current(), data->pMessage);
        else if (severity == VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
            logger->omen("{}", std::source_location::current(), data->pMessage);
        else
            logger->scribe("{}", std::source_location::current(), data->pMessage);
        return VK_FALSE;
    }

    std::expected<void, std::string> createDebugMessenger(InstanceResources& resources, Alpha::Chronicler& logger) {
        auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(resources.instance, "vkCreateDebugUtilsMessengerEXT"));
        resources.destroyMessenger = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(
            vkGetInstanceProcAddr(resources.instance, "vkDestroyDebugUtilsMessengerEXT"));
        if (!create || !resources.destroyMessenger) return std::unexpected("Vulkan debug messenger functions unavailable");
        const VkDebugUtilsMessengerCreateInfoEXT info{
            .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
            .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_VERBOSE_BIT_EXT |
                               VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT,
            .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                           VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT,
            .pfnUserCallback = debugCallback,
            .pUserData = &logger
        };
        VkDebugUtilsMessengerEXT messenger;
        VkResult result = create(resources.instance, &info, nullptr, &messenger);
        if (result != VK_SUCCESS) return std::unexpected("vkCreateDebugUtilsMessengerEXT failed: " + std::to_string(result));
        resources.messenger = messenger;
        return {};
    }
}

namespace Alpha {
    std::expected<void, std::string> VulkanResourceLoader::loadInstance(DependencyResolver& resolver, bool debug) {
        auto resources = std::make_shared<InstanceResources>();
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO))
            return std::unexpected(std::string("SDL video initialization failed: ") + SDL_GetError());
        resources->videoInitialized = true;
        if (!SDL_Vulkan_LoadLibrary(nullptr))
            return std::unexpected(std::string("SDL_Vulkan_LoadLibrary: ") + SDL_GetError());
        resources->libraryLoaded = true;

        auto& logger = *Logger::getChronicler();
        VulkanExtensionBuilder builder(logger);
        auto extensions = builder.collectInstanceExtensions(debug);
        if (!extensions) return std::unexpected(extensions.error());
        auto layers = builder.collectInstanceLayers(debug);
        if (!layers) return std::unexpected(layers.error());

        // Do not import vkEnumerateInstanceVersion on machines with a 1.0 loader.
        uint32_t version = VK_API_VERSION_1_0;
        const auto queryVersion = reinterpret_cast<PFN_vkEnumerateInstanceVersion>(
            vkGetInstanceProcAddr(nullptr, "vkEnumerateInstanceVersion"));
        if (queryVersion && queryVersion(&version) != VK_SUCCESS) version = VK_API_VERSION_1_0;
        const VkApplicationInfo app{
            .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
            .pApplicationName = "AlphaRenderer",
            .applicationVersion = VK_MAKE_VERSION(ALPHA_RENDERER_VERSION_MAJOR, ALPHA_RENDERER_VERSION_MINOR, ALPHA_RENDERER_VERSION_PATCH),
            .pEngineName = "AlphaEngine",
            .engineVersion = VK_MAKE_VERSION(ENGINE_VERSION_MAJOR, ENGINE_VERSION_MINOR, ENGINE_VERSION_PATCH),
            .apiVersion = version >= VK_API_VERSION_1_2 ? VK_API_VERSION_1_2 : VK_API_VERSION_1_0
        };
        const bool portable = std::ranges::contains(*extensions, std::string_view(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME));
        const VkInstanceCreateInfo info{
            .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
            .flags = portable ? VkInstanceCreateFlags{VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR} : 0u,
            .pApplicationInfo = &app,
            .enabledLayerCount = static_cast<uint32_t>(layers->size()),
            .ppEnabledLayerNames = layers->data(),
            .enabledExtensionCount = static_cast<uint32_t>(extensions->size()),
            .ppEnabledExtensionNames = extensions->data()
        };
        VkInstance instance;
        VkResult result = vkCreateInstance(&info, nullptr, &instance);
        if (result != VK_SUCCESS) return std::unexpected("vkCreateInstance failed: " + std::to_string(result));
        resources->instance = instance;
        if (debug) {
            if (auto messenger = createDebugMessenger(*resources, logger); !messenger) return messenger;
        }

        std::shared_ptr<const VkInstance> handle(resources, &resources->instance);
        auto registered = resolver.registerShared(std::move(handle), "vulkan.instance");
        if (registered) logger.tiding("Vulkan instance created");
        return registered;
    }
}
