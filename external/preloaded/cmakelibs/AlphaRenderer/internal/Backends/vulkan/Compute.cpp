#include "Compute.hpp"
#include "VulkanCheck.hpp"
#include <algorithm>

namespace Alpha::Engine::Render {

ComputePass::~ComputePass() {
    vkDestroyPipeline(device_, pipeline_, nullptr);
    vkDestroyPipelineLayout(device_, layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, descriptors_, nullptr);
}

Status ComputePass::init(const ShaderProgram& shader, const VkPhysicalDeviceLimits& limits, VkExtent2D size) {
    const auto [x, y, z] = shader.localSize;
    if (!x || !y || z != 1 || x > limits.maxComputeWorkGroupSize[0] || y > limits.maxComputeWorkGroupSize[1] ||
        x > limits.maxComputeWorkGroupInvocations / y)
        return fail("Compute work group exceeds device limits or is not 2D");
    width_ = 1 + (size.width - 1) / x;
    height_ = 1 + (size.height - 1) / y;
    if (width_ > limits.maxComputeWorkGroupCount[0] || height_ > limits.maxComputeWorkGroupCount[1])
        return fail("Dispatch dimensions exceed device limits");

    const auto in = shader.computeInputs.size(), out = shader.computeOutputs.size();
    if (in != shader.inputBuffers.size() || out != shader.outputBuffers.size())
        return fail("Compute resource types are missing");
    const auto reads = std::size_t(std::ranges::count(shader.inputBuffers, true));
    const auto writes = std::size_t(std::ranges::count(shader.outputBuffers, true));
    if (writes && VkDeviceSize(size.width) * size.height > limits.maxStorageBufferRange / (4 * sizeof(float)))
        return fail("Compute buffer exceeds device range");
    if (!out || in - reads > std::min({limits.maxPerStageDescriptorSamplers, limits.maxDescriptorSetSamplers,
                                      limits.maxPerStageDescriptorSampledImages, limits.maxDescriptorSetSampledImages}) ||
        out - writes > std::min(limits.maxPerStageDescriptorStorageImages, limits.maxDescriptorSetStorageImages) ||
        reads + writes > std::min(limits.maxPerStageDescriptorStorageBuffers, limits.maxDescriptorSetStorageBuffers) ||
        in + out > limits.maxPerStageResources)
        return fail("Compute descriptors exceed device limits");
    const auto count = static_cast<std::uint32_t>(in + out);
    std::vector<VkDescriptorSetLayoutBinding> bindings(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const bool buffer = i < in ? shader.inputBuffers[i] : shader.outputBuffers[i - in];
        const auto type = buffer ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER :
            i < in ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        bindings[i] = {i, type, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    }
    const VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                                nullptr, 0, count, bindings.data()};
    if (auto status = createHandle(descriptors_, "Compute descriptor layout", vkCreateDescriptorSetLayout, device_, &info);
        !status) return status;
    const VkPushConstantRange params{VK_SHADER_STAGE_COMPUTE_BIT, 0, 4 * sizeof(float)};
    const VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, nullptr, 0, 1,
                                            &descriptors_, 1, &params};
    if (auto status = createHandle(layout_, "Compute pipeline layout", vkCreatePipelineLayout, device_, &layout);
        !status) return status;

    VkShaderModule module{};
    const VkShaderModuleCreateInfo code{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0,
                                        shader.spirv.size() * sizeof(std::uint32_t), shader.spirv.data()};
    if (auto status = createHandle(module, "Compute shader module", vkCreateShaderModule, device_, &code);
        !status) return status;
    const VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                               nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
    const VkComputePipelineCreateInfo kernel{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, nullptr, 0,
                                             stage, layout_, VK_NULL_HANDLE, -1};
    auto status = createHandle(pipeline_, "Compute pipeline", vkCreateComputePipelines, device_,
                               VkPipelineCache{}, 1u, &kernel);
    vkDestroyShaderModule(device_, module, nullptr);
    return status;
}

Status ComputePass::bind(Bindings& instance, VkDescriptorPool pool, VkSampler sampler,
                         std::span<const Target> inputs, std::span<const Target> outputs) const {
    const VkDescriptorSetAllocateInfo alloc{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                           nullptr, pool, 1, &descriptors_};
    if (auto status = check(vkAllocateDescriptorSets(device_, &alloc, &instance.set), "Compute descriptor set");
        !status) return status;
    const auto count = static_cast<std::uint32_t>(inputs.size() + outputs.size());
    std::vector<VkDescriptorImageInfo> descriptors(count);
    std::vector<VkDescriptorBufferInfo> buffers(count);
    std::vector<VkWriteDescriptorSet> writes(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        const bool sampled = i < inputs.size();
        const auto& resource = sampled ? inputs[i] : outputs[i - inputs.size()];
        if (resource.buffer) {
            buffers[i] = {resource.buffer, 0, VK_WHOLE_SIZE};
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, instance.set, i, 0, 1,
                         VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buffers[i], nullptr};
            continue;
        }
        if (sampled) descriptors[i] = {sampler, resource.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        else descriptors[i] = {VK_NULL_HANDLE, resource.view, VK_IMAGE_LAYOUT_GENERAL};
        writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, instance.set, i, 0, 1,
                     sampled ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
                     &descriptors[i], nullptr, nullptr};
    }
    vkUpdateDescriptorSets(device_, count, writes.data(), 0, nullptr);

    for (auto output : outputs) {
        if (output.buffer) continue;
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        instance.before.push_back({VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
            VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_WRITE_BIT,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED,
            output.image, range});
        instance.after.push_back({VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, nullptr,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, output.image, range});
    }
    return {};
}

void ComputePass::record(VkCommandBuffer command, const Bindings& instance, const std::array<float, 4>& params) const {
    constexpr auto stages = VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    const VkMemoryBarrier inputs{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr,
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
        VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    const auto count = static_cast<std::uint32_t>(instance.before.size());
    vkCmdPipelineBarrier(command, stages, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0,
                         1, &inputs, 0, nullptr, count, instance.before.data());
    vkCmdBindPipeline(command, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline_);
    vkCmdBindDescriptorSets(command, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &instance.set, 0, nullptr);
    vkCmdPushConstants(command, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(params), params.data());
    vkCmdDispatch(command, width_, height_, 1);
    vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, stages, 0,
                         0, nullptr, 0, nullptr, count, instance.after.data());
}

}
