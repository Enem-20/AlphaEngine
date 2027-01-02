#include "Presentation.hpp"
#include "EmbeddedFrame.hpp"
#include "IndexedCapacity.hpp"
#include "VulkanCheck.hpp"

#include <algorithm>
#include <string_view>

namespace Alpha::Engine::Render {
namespace {

template<class T, class Query, class... Args>
Result<std::vector<T>> enumerate(const char* operation, Query query, Args... args) {
    std::vector<T> items;
    for (;;) {
        std::uint32_t count{};
        if (auto status = check(query(args..., &count, nullptr), operation); !status)
            return std::unexpected(std::move(status).error());
        items.resize(count);
        if (!count) return items;
        const auto result = query(args..., &count, items.data());
        if (result == VK_INCOMPLETE) continue;
        if (auto status = check(result, operation); !status)
            return std::unexpected(std::move(status).error());
        items.resize(count);
        return items;
    }
}

Result<VkSurfaceFormatKHR> chooseFormat(VkPhysicalDevice gpu, VkSurfaceKHR surface) {
    auto options = enumerate<VkSurfaceFormatKHR>("Query surface formats",
        vkGetPhysicalDeviceSurfaceFormatsKHR, gpu, surface);
    if (!options) return std::unexpected(std::move(options).error());
    if (options->size() == 1 && options->front().format == VK_FORMAT_UNDEFINED)
        return VkSurfaceFormatKHR{VK_FORMAT_B8G8R8A8_UNORM, options->front().colorSpace};
    for (auto format : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_UNORM,
                        VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB})
        for (auto option : *options)
            if (option.format == format && option.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                return option;
    return {};
}

Result<VkCompositeAlphaFlagBitsKHR> chooseAlpha(VkCompositeAlphaFlagsKHR supported) {
    for (auto mode : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                      VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR})
        if (supported & static_cast<VkCompositeAlphaFlagsKHR>(mode)) return mode;
    return fail("No supported Vulkan composite alpha mode");
}

struct Adapter {
    VkPhysicalDevice gpu{};
    std::uint32_t graphics = VK_QUEUE_FAMILY_IGNORED;
    std::uint32_t present = VK_QUEUE_FAMILY_IGNORED;
    std::uint32_t timestampBits{};
    bool portability{}, timeline{}, sync2{}, compute{}, memoryBudget{}, bindless{};

    int score() const { return (compute ? 6 : 0) + (graphics == present ? 3 : 0) + timeline + sync2; }
};

constexpr auto portabilitySubset = "VK_KHR_portability_subset";

Result<Adapter> chooseAdapter(VkInstance instance, VkSurfaceKHR surface, const GraphicsOptions& options) {
    const auto coreQuery = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(
        vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceFeatures2"));
    const auto query = coreQuery ? coreQuery : reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2KHR>(
        vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceFeatures2KHR"));
    Adapter best;
    auto devices = enumerate<VkPhysicalDevice>("Enumerate GPUs", vkEnumeratePhysicalDevices, instance);
    if (!devices) return std::unexpected(std::move(devices).error());
    for (auto gpu : *devices) {
        Adapter candidate{gpu};
        auto extensions = enumerate<VkExtensionProperties>("Enumerate device extensions",
            vkEnumerateDeviceExtensionProperties, gpu, nullptr);
        if (!extensions) return std::unexpected(std::move(extensions).error());
        auto supports = [&](std::string_view name) {
            return std::ranges::any_of(*extensions, [=](const auto& e) { return e.extensionName == name; });
        };
        if (surface && !supports(VK_KHR_SWAPCHAIN_EXTENSION_NAME)) continue;
        candidate.portability = supports(portabilitySubset);
        candidate.memoryBudget = supports(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME);
        if (candidate.portability && !query) continue;

        std::uint32_t count{};
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        vkGetPhysicalDeviceQueueFamilyProperties(gpu, &count, families.data());
        int familyScore = -1;
        for (std::uint32_t i = 0; i < count; ++i) {
            if (!families[i].queueCount) continue;
            const bool graphics = (families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0;
            VkBool32 present = graphics;
            if (surface) {
                const auto result = vkGetPhysicalDeviceSurfaceSupportKHR(gpu, i, surface, &present);
                if (auto status = check(result, "Query present support"); !status)
                    return std::unexpected(std::move(status).error());
            }
            const bool compute = families[i].queueFlags & VK_QUEUE_COMPUTE_BIT;
            const int score = (compute ? 2 : 0) + (present ? 1 : 0);
            if (graphics && score > familyScore) {
                familyScore = score;
                candidate.graphics = i;
                candidate.timestampBits = families[i].timestampValidBits;
                candidate.compute = compute;
                if (present) candidate.present = i;
            }
            if (present && candidate.present == VK_QUEUE_FAMILY_IGNORED) candidate.present = i;
            if (graphics && present && compute) break;
        }
        if (candidate.graphics == VK_QUEUE_FAMILY_IGNORED || candidate.present == VK_QUEUE_FAMILY_IGNORED) continue;
        if (surface) {
            auto selected = chooseFormat(gpu, surface);
            if (!selected) return std::unexpected(std::move(selected).error());
            if (selected->format == VK_FORMAT_UNDEFINED) continue;
        }

        if (query) {
            VkPhysicalDeviceFeatures2KHR features{};
            features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2_KHR;
            VkPhysicalDeviceTimelineSemaphoreFeaturesKHR timeline{
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR, nullptr, VK_FALSE};
            if (options.timelineSemaphore && supports(VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME))
                features.pNext = &timeline;
            VkPhysicalDeviceSynchronization2FeaturesKHR sync{
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR, features.pNext, VK_FALSE};
            if (options.synchronization2 && supports(VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME))
                features.pNext = &sync;
            VkPhysicalDeviceDescriptorIndexingFeatures indexing{};
            if (options.bindlessTextures && coreQuery) {
                VkPhysicalDeviceProperties properties{};
                vkGetPhysicalDeviceProperties(gpu, &properties);
                const auto& l = properties.limits;
                if (properties.apiVersion >= VK_API_VERSION_1_2 &&
                    std::min({l.maxDescriptorSetSamplers, l.maxDescriptorSetSampledImages,
                              l.maxPerStageDescriptorSamplers, l.maxPerStageDescriptorSampledImages,
                              l.maxPerStageResources}) >= vulkan::indexedCapacity) {
                    indexing.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES;
                    indexing.pNext = features.pNext;
                    features.pNext = &indexing;
                }
            }
            if (features.pNext) query(gpu, &features);
            candidate.bindless = indexing.shaderSampledImageArrayNonUniformIndexing;
            candidate.timeline = timeline.timelineSemaphore;
            candidate.sync2 = sync.synchronization2;
        }
        if (!best.gpu || candidate.score() > best.score()) best = candidate;
    }
    if (!best.gpu) return fail(surface ? "No Vulkan GPU supports graphics and presentation to this surface" :
                                       "No Vulkan GPU supports offscreen graphics");
    return best;
}

}

Status VulkanDevice::init(VkInstance instance, VkSurfaceKHR surface, const GraphicsOptions& options) {
    if (!instance) return fail("Missing Vulkan instance");
    auto adapter = chooseAdapter(instance, surface, options);
    if (!adapter) return std::unexpected(std::move(adapter).error());
    physical = adapter->gpu;
    // This is a physical-device query. It needs the instance extension, not an extra logical-device feature.
    if (adapter->memoryBudget)
        memoryProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties2KHR>(
            vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceMemoryProperties2KHR"));
    family = adapter->graphics;
    timestampBits = adapter->timestampBits;
    presentFamily = adapter->present;

    const float priority = 1.f;
    const VkDeviceQueueCreateInfo queues[]{
        {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, family, 1, &priority},
        {VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, nullptr, 0, presentFamily, 1, &priority}};
    VkPhysicalDeviceFeatures supported{}, enabled{};
    vkGetPhysicalDeviceFeatures(physical, &supported);
    enabled.fullDrawIndexUint32 = supported.fullDrawIndexUint32;
    enabled.fillModeNonSolid = supported.fillModeNonSolid;
    enabled.geometryShader = supported.geometryShader;
    enabled.tessellationShader = supported.tessellationShader;
    enabled.textureCompressionBC = supported.textureCompressionBC;
    enabled.textureCompressionETC2 = supported.textureCompressionETC2;
    if (options.gpuVisibility != GpuVisibility::Off && adapter->compute) {
        enabled.drawIndirectFirstInstance = supported.drawIndirectFirstInstance;
        enabled.multiDrawIndirect = supported.multiDrawIndirect;
    }
    VkDeviceCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    info.pEnabledFeatures = &enabled;
    info.queueCreateInfoCount = family == presentFamily ? 1 : 2;
    info.pQueueCreateInfos = queues;
    const char* names[4]{};
    info.ppEnabledExtensionNames = names;
    if (surface) names[info.enabledExtensionCount++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    if (adapter->portability) names[info.enabledExtensionCount++] = portabilitySubset;
    const auto required = info.enabledExtensionCount;

    VkPhysicalDeviceTimelineSemaphoreFeaturesKHR timeline{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES_KHR, nullptr, VK_TRUE};
    if (adapter->timeline) {
        names[info.enabledExtensionCount++] = VK_KHR_TIMELINE_SEMAPHORE_EXTENSION_NAME;
        info.pNext = &timeline;
    }
    VkPhysicalDeviceSynchronization2FeaturesKHR sync{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SYNCHRONIZATION_2_FEATURES_KHR, adapter->timeline ? &timeline : nullptr, VK_TRUE};
    if (adapter->sync2) {
        names[info.enabledExtensionCount++] = VK_KHR_SYNCHRONIZATION_2_EXTENSION_NAME;
        info.pNext = &sync;
    }

    VkPhysicalDeviceDescriptorIndexingFeatures indexing{};
    if (adapter->bindless) {
        indexing.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES;
        indexing.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
        indexing.pNext = adapter->sync2 ? static_cast<void*>(&sync) : adapter->timeline ? &timeline : nullptr;
        info.pNext = &indexing;
    }
    auto result = createHandle(device, "Create Vulkan device", vkCreateDevice, physical, &info);
    if (!result && info.pNext == &indexing) {
        info.pNext = indexing.pNext;
        result = createHandle(device, "Create Vulkan device", vkCreateDevice, physical, &info);
    }
    if (!result && info.pNext) {
        info.enabledExtensionCount = required;
        info.pNext = nullptr;
        result = createHandle(device, "Create Vulkan device", vkCreateDevice, physical, &info);
    }
    if (!result) {
        enabled = {};
        enabled.fullDrawIndexUint32 = supported.fullDrawIndexUint32;
        result = createHandle(device, "Create Vulkan device", vkCreateDevice, physical, &info);
    }
    if (!result) return result;
    bindlessTextures = info.pNext == &indexing;
    compute = adapter->compute;
    textureBC = enabled.textureCompressionBC;
    textureETC2 = enabled.textureCompressionETC2;
    textureBudgetMiB = options.textureBudgetMiB;
    VkPhysicalDeviceProperties properties{};
    vkGetPhysicalDeviceProperties(physical, &properties);
    pipelineCache.open(device, properties);
    if (enabled.drawIndirectFirstInstance) {
        const auto& l = properties.limits;
        multiDrawIndirect = enabled.multiDrawIndirect && l.maxDrawIndirectCount >= 64;
        if ((options.gpuVisibility == GpuVisibility::On || properties.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) &&
            l.maxPerStageDescriptorStorageBuffers >= 4 && l.maxDescriptorSetStorageBuffers >= 4 &&
            l.maxComputeWorkGroupSize[0] >= 64 && l.maxComputeWorkGroupInvocations >= 64)
            gpuVisibility = options.gpuVisibility;
    }
    wireframe = enabled.fillModeNonSolid;
    geometry = enabled.geometryShader;
    tessellation = enabled.tessellationShader;
    if (info.pNext && adapter->timeline)
        waitSemaphores = reinterpret_cast<PFN_vkWaitSemaphoresKHR>(vkGetDeviceProcAddr(device, "vkWaitSemaphoresKHR"));
    if (info.pNext && adapter->sync2)
        submit2 = reinterpret_cast<PFN_vkQueueSubmit2KHR>(vkGetDeviceProcAddr(device, "vkQueueSubmit2KHR"));
    vkGetDeviceQueue(device, family, 0, &queue);
    vkGetDeviceQueue(device, presentFamily, 0, &presentQueue);
    return {};
}

VulkanDevice::~VulkanDevice() {
    pipelineCache.close();
    if (device) vkDestroyDevice(device, nullptr);
}

Presentation::Presentation(const VulkanDevice& gpu, VkSurfaceKHR surface, const FrameOutput& output)
    : gpu_(gpu), surface_(surface) {
    if (!surface_) embedded = std::make_unique<vulkan::EmbeddedFrame>(gpu, output);
}

Status Presentation::checkSupport() const {
    if (embedded) return {};
    VkBool32 supported{};
    const auto result = vkGetPhysicalDeviceSurfaceSupportKHR(gpu_.physical, gpu_.presentFamily, surface_, &supported);
    if (auto status = check(result, "Query window present support"); !status) return status;
    if (!supported) return fail("The shared Vulkan queue cannot present to this window");
    return {};
}

Result<PresentMode> Presentation::choosePresentMode(PresentMode requested) const {
    if (embedded) return PresentMode::Immediate;
    auto modes = enumerate<VkPresentModeKHR>("Query window present modes",
        vkGetPhysicalDeviceSurfacePresentModesKHR, gpu_.physical, surface_);
    if (!modes) return std::unexpected(std::move(modes).error());
    if (requested == PresentMode::Immediate && std::ranges::contains(*modes, VK_PRESENT_MODE_IMMEDIATE_KHR))
        return PresentMode::Immediate;
    if (requested != PresentMode::Fifo && std::ranges::contains(*modes, VK_PRESENT_MODE_MAILBOX_KHR))
        return PresentMode::Mailbox;
    return PresentMode::Fifo;
}

Presentation::~Presentation() {
    if (!embedded) releaseSwapchain();
}

void Presentation::releaseSwapchain() noexcept {
    const auto device = gpu_.device;
    for (auto semaphore : finished) vkDestroySemaphore(device, semaphore, nullptr);
    for (auto view : views) vkDestroyImageView(device, view, nullptr);
    if (swapchain) vkDestroySwapchainKHR(device, swapchain, nullptr);
    finished.clear();
    views.clear();
    images.clear();
    swapchain = VK_NULL_HANDLE;
    format = VK_FORMAT_UNDEFINED;
    extent = {};
    canReadback = false;
}

Result<bool> Presentation::resize(VkExtent2D desired, PresentMode mode) {
    if (embedded) {
        if (auto status = embedded->resize(desired); !status) return std::unexpected(std::move(status).error());
        views.assign(1, embedded->view());
        extent = desired;
        format = embedded->format;
        activeMode = PresentMode::Immediate;
        return true;
    }
    auto result = createSwapchain(desired, mode);
    if (!result || !*result) releaseSwapchain();
    else activeMode = mode;
    return result;
}

Result<bool> Presentation::createSwapchain(VkExtent2D desired, PresentMode mode) {
    const auto device = gpu_.device;
    if (!desired.width || !desired.height) return false;
    VkSurfaceCapabilitiesKHR caps{};
    auto result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu_.physical, surface_, &caps);
    if (result == VK_ERROR_OUT_OF_DATE_KHR) return false;
    if (auto status = check(result, "Query surface capabilities"); !status)
        return std::unexpected(std::move(status).error());
    if (!caps.currentExtent.width || !caps.currentExtent.height ||
        !caps.maxImageExtent.width || !caps.maxImageExtent.height) return false;
    if (caps.currentExtent.width == UINT32_MAX) {
        desired.width = std::clamp(desired.width, caps.minImageExtent.width, caps.maxImageExtent.width);
        desired.height = std::clamp(desired.height, caps.minImageExtent.height, caps.maxImageExtent.height);
    } else {
        desired = caps.currentExtent;
    }

    auto selected = chooseFormat(gpu_.physical, surface_);
    if (!selected) return std::unexpected(std::move(selected).error());
    if (selected->format == VK_FORMAT_UNDEFINED || !(caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
        return fail("No compatible Vulkan swapchain color attachment");
    VkSwapchainCreateInfoKHR info{};
    info.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    info.surface = surface_;
    info.minImageCount = caps.minImageCount + 1;
    if (caps.maxImageCount) info.minImageCount = std::min(info.minImageCount, caps.maxImageCount);
    info.imageFormat = selected->format;
    info.imageColorSpace = selected->colorSpace;
    info.imageExtent = desired;
    info.imageArrayLayers = 1;
    info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
    const std::uint32_t families[]{gpu_.family, gpu_.presentFamily};
    if (gpu_.family != gpu_.presentFamily) {
        info.imageSharingMode = VK_SHARING_MODE_CONCURRENT;
        info.queueFamilyIndexCount = 2;
        info.pQueueFamilyIndices = families;
    } else {
        info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    }
    info.preTransform = caps.currentTransform;
    auto alpha = chooseAlpha(caps.supportedCompositeAlpha);
    if (!alpha) return std::unexpected(std::move(alpha).error());
    info.compositeAlpha = *alpha;
    switch (mode) {
    case PresentMode::Fifo: info.presentMode = VK_PRESENT_MODE_FIFO_KHR; break;
    case PresentMode::Mailbox: info.presentMode = VK_PRESENT_MODE_MAILBOX_KHR; break;
    case PresentMode::Immediate: info.presentMode = VK_PRESENT_MODE_IMMEDIATE_KHR; break;
    }
    info.clipped = VK_TRUE;
    info.oldSwapchain = swapchain;

    VkSwapchainKHR next{};
    result = vkCreateSwapchainKHR(device, &info, nullptr, &next);
    releaseSwapchain();
    if (result == VK_ERROR_OUT_OF_DATE_KHR) return false;
    if (auto status = check(result, "Create swapchain"); !status)
        return std::unexpected(std::move(status).error());
    swapchain = next;
    format = selected->format;
    extent = desired;
    canReadback = (info.imageUsage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
    auto nextImages = enumerate<VkImage>("Get swapchain images", vkGetSwapchainImagesKHR, device, swapchain);
    if (!nextImages) return std::unexpected(std::move(nextImages).error());
    images = std::move(*nextImages);
    if (images.empty()) return fail("Empty Vulkan swapchain");
    views.reserve(images.size());
    finished.reserve(images.size());
    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    for (auto image : images) {
        viewInfo.image = image;
        VkImageView view{};
        auto viewStatus = check(vkCreateImageView(device, &viewInfo, nullptr, &view), "Create swapchain view");
        if (!viewStatus) return std::unexpected(std::move(viewStatus).error());
        views.push_back(view);
        VkSemaphore semaphore{};
        auto signalStatus = check(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &semaphore),
                                  "Create present semaphore");
        if (!signalStatus) return std::unexpected(std::move(signalStatus).error());
        finished.push_back(semaphore);
    }
    return true;
}

}
