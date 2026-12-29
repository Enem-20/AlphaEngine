#pragma once

#include "Presentation.hpp"
#include "../GpuTimeline.hpp"

namespace Alpha::Engine::Render::vulkan {

class GpuTimer {
public:
    struct DrawStamp {
        std::size_t job;
        std::uint32_t first;
        GpuPass pass;
        unsigned query;
    };
    struct DrawStamps {
        VkQueryPool pool{};
        std::span<const DrawStamp> stamps;
        void before(VkCommandBuffer cmd, std::uint32_t first) {
            if (stamps.empty() || stamps.front().first != first) return;
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool, stamps.front().query);
            stamps = stamps.subspan(1);
        }
    };

private:
    VkDevice device_{};
    VkQueryPool pool_{};
    std::uint32_t session_{};
    float period_{};
    GpuTimeline timeline_;
    std::vector<DrawStamp> draws_;

    void init(const VulkanDevice& gpu) {
        device_ = gpu.device;
        if (!gpu.timestampBits) return;
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(gpu.physical, &properties);
        period_ = properties.limits.timestampPeriod;
        const VkQueryPoolCreateInfo create{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, nullptr, 0,
                                            VK_QUERY_TYPE_TIMESTAMP, GpuTimeline::queries, 0};
        if (vkCreateQueryPool(device_, &create, nullptr, &pool_) != VK_SUCCESS) pool_ = {};
    }

public:
    GpuTimer() = default;
    GpuTimer(const GpuTimer&) = delete;
    ~GpuTimer() { if (pool_) vkDestroyQueryPool(device_, pool_, nullptr); }

    static constexpr std::uint64_t ticks(std::uint64_t first, std::uint64_t last, unsigned bits) {
        return GpuTimeline::ticks(first, last, bits);
    }

    // Prepare before parallel recording. Workers only read their own timestamps,
    // and the primary command buffer resets the pool before any of them execute.
    void prepare(const VulkanDevice& gpu, GpuProfile::Request request, const auto& jobs,
                 const auto& runs, std::span<const Quad> quads) {
        draws_.clear();
        if (!request) return;
        if (!device_) init(gpu);
        if (!pool_) return request.publish(GpuProfile::unavailable);
        if (session_ == request.session) {
            std::uint64_t times[GpuTimeline::queries];
            const auto status = vkGetQueryPoolResults(device_, pool_, 0, timeline_.end() + 1, sizeof(times),
                                                       times, sizeof(times[0]), VK_QUERY_RESULT_64_BIT);
            if (status == VK_SUCCESS) request.publish(timeline_.sample(times, gpu.timestampBits, period_));
            else if (status != VK_NOT_READY) request.publish(GpuProfile::unavailable);
        }
        session_ = 0;
        timeline_.reset();
        auto current = GpuPass::Geometry;
        for (std::size_t i = 0; i < jobs.size(); ++i) {
            const auto& job = jobs[i];
            if (i && job.scene != jobs[i - 1].scene) current = GpuPass::Geometry;
            for (auto r = job.first; r < job.end; ++r) {
                const auto first = runs[r].first;
                const auto pass = drawPass(quads[first]);
                if (pass == current) continue;
                const auto query = timeline_.reserve();
                if (!query) return;
                draws_.push_back({i, first, pass, query});
                current = pass;
            }
        }
    }

    DrawStamps job(std::size_t index) const {
        if (draws_.empty()) return {};
        const auto range = std::ranges::equal_range(draws_, index, {}, &DrawStamp::job);
        return {pool_, range};
    }

    void begin(VkCommandBuffer cmd) {
        if (!pool_) return;
        vkCmdResetQueryPool(cmd, pool_, 0, GpuTimeline::queries);
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, pool_, 0);
    }
    void pass(VkCommandBuffer cmd, GpuPass pass) {
        if (!pool_) return;
        if (auto query = timeline_.mark(pass))
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, query);
    }
    void scene(VkCommandBuffer cmd, std::size_t first, std::size_t count) {
        pass(cmd, GpuPass::Geometry);
        for (auto it = std::ranges::lower_bound(draws_, first, {}, &DrawStamp::job);
             it != draws_.end() && it->job < first + count; ++it)
            timeline_.append(it->pass, it->query);
    }
    void end(VkCommandBuffer cmd, GpuProfile::Request request) {
        if (!pool_) return;
        vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, pool_, timeline_.end());
        session_ = request.session;
    }
};

}
