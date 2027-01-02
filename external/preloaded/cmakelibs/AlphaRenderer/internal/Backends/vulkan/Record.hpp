#pragma once

#include "GraphTargets.hpp"
#include "GpuTimer.hpp"
#include "Textures.hpp"
#include "SpriteStream.hpp"
#include "Visibility.hpp"
#include "VulkanCheck.hpp"

namespace Alpha::Engine::Render {

struct DrawSource {
    VkExtent2D window;
    std::span<const Quad> quads;
    const TextureBatch& textures;
    VkBuffer instances;
    VkDeviceSize meshOffset{};
    VkDeviceSize indexOffset{};
    const vulkan::Visibility* visibility{};
};

inline void recordDraws(VkCommandBuffer cmd, const Pipeline& pipeline, GraphTargets::View target,
                        const Pipeline::Batch& programs, const DrawSource& source, std::span<const vulkan::DrawRun> runs,
                        vulkan::GpuTimer::DrawStamps timestamps = {}) {
    const auto& [window, quads, textures, instances, meshOffset, indexOffset, visibility] = source;
    const auto extent = target.extent;
    const VkViewport viewport{0, 0, static_cast<float>(extent.width), static_cast<float>(extent.height), 0, 1};
    const VkRect2D rect{{0, 0}, extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &rect);
    VkPipeline previousPipeline{};
    VkDescriptorSet previousSet{};
    VkBuffer previousModel{};
    VkBuffer previousStream{};
    const RasterState* stencil{};
    bool needsScale = true;
    TextureBatch::Samplers previousSamplers{};
    const auto descriptors = textures.descriptors();
    const float width = static_cast<float>(window.width), height = static_cast<float>(window.height);
    const float scale[]{2.f / width, 2.f / height};
    bool bound = false, meshBound = false;
    VkDeviceSize boundIndices = VK_WHOLE_SIZE;
    for (const auto& [i, instance, count] : runs) {
        timestamps.before(cmd, i);
        const auto& quad = quads[i];
        const bool indexed = textures.indexed(i);
        const auto layout = indexed ? pipeline.indexedLayout : pipeline.layout;
        const auto variant = programs.draws.empty() ? pipeline.sprite(std::to_underlying(quad.blend), indexed)
                                                    : programs[i];
        if (previousPipeline != variant) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, variant);
            previousPipeline = variant;
            stencil = nullptr;
        }
        if (quad.state.stencil != Compare::Off) {
            const auto& state = quad.state;
            if (!stencil || stencil->reference != state.reference)
                vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, state.reference);
            if (!stencil || stencil->readMask != state.readMask)
                vkCmdSetStencilCompareMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, state.readMask);
            if (!stencil || stencil->writeMask != state.writeMask)
                vkCmdSetStencilWriteMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, state.writeMask);
            stencil = &state;
        }
        const auto albedo = quad.renderTexture < target.textures.size() ? target.textures[quad.renderTexture]
            : target.albedo ? target.albedo : descriptors[i];
        if (previousSet != albedo) {
            previousSet = albedo;
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout,
                                    0, 1, &previousSet, 0, nullptr);
            if (indexed) previousSamplers = {};
        }
        if (quad.gpuVisibility && visibility) {
            const float aspect = viewport.height / viewport.width;
            vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(aspect), &aspect);
            if (visibility->draw(cmd, i)) {
                previousModel = {};
                meshBound = false;
                boundIndices = VK_WHOLE_SIZE;
                needsScale = true;
                continue;
            }
        }
        if (indexed) {
            const auto offset = indexOffset + (quad.mesh ? meshOffset / sizeof(SpriteInstance) * sizeof(std::uint32_t) : 0);
            if (boundIndices != offset) {
                vkCmdBindVertexBuffers(cmd, vulkan::SpriteStream::indexBinding, 1, &instances, &offset);
                boundIndices = offset;
            }
        }
        if (const auto* shader = quad.shader) {
            if (shader->program->hasMaterialSet()) {
                const auto& material = textures.material(i);
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, material.pipeline,
                                        1, 1, &material.set, shader->program->uniformWords ? 1u : 0u,
                                        &material.offset);
                previousSamplers = {};
            } else if (!shader->textures.empty()) {
                const auto& sets = textures.samplers(i);
                if (previousSamplers != sets) {
                    const auto samplerCount = static_cast<std::uint32_t>(shader->textures.size());
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline.layout,
                                            1, samplerCount, sets.data(), 0, nullptr);
                    previousSamplers = sets;
                }
            }
            if (const auto push = shader->pushConstants(); !push.empty())
                vkCmdPushConstants(cmd, pipeline.layout, VK_SHADER_STAGE_FRAGMENT_BIT,
                                   Pipeline::parameterOffset, static_cast<std::uint32_t>(push.size_bytes()),
                                   push.data());
        }
        if (quad.mesh) {
            const auto& model = textures.mesh(i);
            if (model.buffer != previousModel) {
                constexpr VkDeviceSize zero = 0;
                vkCmdBindVertexBuffers(cmd, 0, 1, &model.buffer, &zero);
                vkCmdBindIndexBuffer(cmd, model.buffer, model.indexOffset, VK_INDEX_TYPE_UINT32);
                previousModel = model.buffer;
            }
            if (auto stream = textures.stream(i); stream && previousStream != stream) {
                constexpr VkDeviceSize zero = 0;
                previousStream = stream;
                vkCmdBindVertexBuffers(cmd, 1, 1, &previousStream, &zero);
            }
            if (instanceMesh(quad)) {
                if (!meshBound) {
                    vkCmdBindVertexBuffers(cmd, vulkan::SpriteStream::meshBinding, 1, &instances, &meshOffset);
                    meshBound = true;
                }
                const float aspect = viewport.height / viewport.width;
                vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(aspect), &aspect);
                vkCmdDrawIndexed(cmd, model.indexCount, count, 0, 0, instance);
                needsScale = true;
                continue;
            }
            const auto values = quad.world() ? meshConstants(quad, viewport.width, viewport.height)
                                             : meshConstants(quad, width, height);
            static_assert(sizeof(values) == Pipeline::parameterOffset);
            vkCmdPushConstants(cmd, pipeline.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(values), &values);
            vkCmdDrawIndexed(cmd, model.indexCount, 1, 0, 0, 0);
            needsScale = true;
        } else {
            if (!bound) {
                constexpr VkDeviceSize zero = 0;
                vkCmdBindVertexBuffers(cmd, vulkan::SpriteStream::binding, 1, &instances, &zero);
                bound = true;
            }
            if (needsScale) {
                vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT,
                                   vulkan::SpriteStream::scaleOffset, sizeof(scale), scale);
                needsScale = false;
            }
            vkCmdDraw(cmd, quad.triangle ? 3 : 6, count, quad.triangle ? 6 : 0, instance);
        }
    }
}

inline Status recordBatch(VkCommandBuffer cmd, const Pipeline& pipeline, GraphTargets::View target,
                          const Pipeline::Batch& programs, const DrawSource& source, std::span<const vulkan::DrawRun> runs,
                          vulkan::GpuTimer::DrawStamps timestamps = {}) {
    VkCommandBufferInheritanceInfo inheritance{};
    inheritance.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO;
    inheritance.renderPass = pipeline.renderPass;
    inheritance.framebuffer = target.framebuffer;
    const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr,
        VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT,
        &inheritance};
    if (auto status = check(vkBeginCommandBuffer(cmd, &begin), "Begin secondary command buffer"); !status)
        return status;
    recordDraws(cmd, pipeline, target, programs, source, runs, timestamps);
    return check(vkEndCommandBuffer(cmd), "End secondary command buffer");
}

}
