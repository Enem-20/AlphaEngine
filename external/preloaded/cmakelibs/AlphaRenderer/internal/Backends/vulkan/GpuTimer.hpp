#pragma once

#include "Presentation.hpp"
#include <Alpha/Contracts/GpuProfile.hpp>

namespace Alpha::Engine::Render::vulkan {

class GpuTimer {
    VkDevice device_{};
    VkQueryPool pool_{};
    GpuProfile::Request previous_{};
    float period_{};

    void init(const VulkanDevice& gpu) {
        device_ = gpu.device;
        if (!gpu.timestampBits) return;
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(gpu.physical, &properties);
        period_ = properties.limits.timestampPeriod;
        const VkQueryPoolCreateInfo create{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0,
                                            VK_QUERY_TYPE_TIMESTAMP, 2, 0};
        if (vkCreateQueryPool(device_, &create, nullptr, &pool_) != VK_SUCCESS) pool_ = {};
    }

public:
    GpuTimer() = default;
    GpuTimer(const GpuTimer&) = delete;
    ~GpuTimer() { if (pool_) vkDestroyQueryPool(device_, pool_, nullptr); }

    static constexpr std::uint64_t ticks(std::uint64_t first, std::uint64_t last, unsigned bits) {
        return (last - first) & (UINT64_MAX >> (64 - bits));
    }

    void begin(const VulkanDevice& gpu, VkCommandBuffer cmd, GpuProfile::Request request) {
        if (!device_) init(gpu);
        if (!pool_) return request.publish(GpuProfile::unavailable);
        if (previous_ && previous_.session == request.session) {
            std::uint64_t times[2]{};
            const auto status = vkGetQueryPoolResults(device_, pool_, 0, 2, sizeof(times), times,
                                                       sizeof(times[0]), VK_QUERY_RESULT_64_BIT);
            if (status == VK_SUCCESS) {
                const auto ns = ticks(times[0], times[1], gpu.timestampBits) * double(period_);
                request.publish(ns < GpuProfile::unavailable ? std::uint64_t(ns) : GpuProfile::unavailable);
            } else if (status != VK_NOT_READY) request.publish(GpuProfile::unavailable);
        }
        previous_ = request;
        vkCmdResetQueryPool(cmd, pool_, 0, 2);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool_, 0);
    }
    void end(VkCommandBuffer cmd) {
        if (pool_) vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, 1);
    }
};

}
